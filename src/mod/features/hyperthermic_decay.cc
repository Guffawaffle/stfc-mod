// [ui].ship_buff_tracker, hyperthermic_decay_tracker and mantis_buff_tracker share a System HUD.
// The game owns their art, timer rings and click details. No detours or uploads.
#include "config.h"
#include "features/features.h"
#include "features/hyperthermic_decay_hud.h"
#include "features/system_buffs.h"

#include "game/hyperthermic_decay.h"

#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
namespace decay_binding = hyperthermic_decay_binding;
using DecayClock        = std::chrono::steady_clock;

// A tick sample belongs to one display update, including failed clock reads.
struct BuffClock {
  std::optional<il2cpp::CallResult<int64_t>> now;

  bool Populate(decay_binding::BuffData* buff, hyperthermic_decay::Observation& data)
  {
    auto expiry = buff->TryExpiryTicks();
    if (expiry && !expiry.value)
      return true;
    if (expiry) {
      data.expiryTicks = expiry.value;
      if (!now)
        now = decay_binding::TryServerTicks();
      if (*now) {
        const auto ticks      = *expiry.value - now->value;
        data.expired          = ticks <= 0;
        data.remainingSeconds = ticks / 10'000'000 + (ticks > 0 && ticks % 10'000'000 != 0);
        return true;
      }
    }
    auto expired = buff->TryHasExpired();
    if (!expired)
      return false;
    data.expired = expired.value;
    return true;
  }
};

struct BuffTracker {
  struct MantisTrace {
    int                                                      seen{}, eligible{};
    std::array<int64_t, system_buffs::kMantisEffects.size()> expiry{};
    bool                                                     operator==(const MantisTrace&) const = default;
  };
  std::optional<MantisTrace>                   previous_mantis;
  hyperthermic_decay_hud::Hud                  hud;
  std::vector<hyperthermic_decay::Observation> observations;
  DecayClock::time_point                       next_context{}, next_update{};
  std::optional<hyperthermic_decay::Rows>      previous;
  std::string_view                             last_status;
  spdlog::level::level_enum                    trace_level = spdlog::level::off;
  il2cpp::GcHandle                             manager_root;
  std::optional<int64_t>                       selected_mantis;
  il2cpp::GcHandle                             selected_fleet;
  std::optional<int64_t>                       selected_ship;
  system_buffs::AbilityTypes<StatusEffectType> ability_types;
  std::vector<hyperthermic_decay_hud::Ability> abilities;
  std::string                                  last_abilities;
  bool                                         enabled = false, in_system = false;

  BuffTracker()
  { observations.reserve(system_buffs::kSlots); }

  bool Read(bool& amplifiers, FleetPlayerData* mantis, hyperthermic_decay_hud::BuffRoots& sources, MantisTrace& sample,
            BuffClock& clock)
  {
    observations.clear();
    const auto current = decay_binding::TryCurrentManager();
    auto*      owner   = current ? current.value : nullptr;
    if (owner != manager_root.Get()) {
      previous.reset();
      manager_root = il2cpp::GcHandle::Strong(owner);
    }
    owner = manager_root.Get<decay_binding::Manager>();
    if (!owner)
      return false;
    // A Manage Ship-only sample already asks the game for a fleet-filtered list.
    if (!amplifiers && !mantis)
      return true;
    const auto acquired = owner->TryActiveBuffs();
    auto       root     = il2cpp::GcHandle::Strong(acquired ? acquired.value : nullptr);
    auto*      list     = root.Get<il2cpp::List<decay_binding::BuffData*>>();
    if (!list)
      return false;
    const auto count = list->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0)
      return false;
    for (int32_t index = 0; index < count.value; ++index) {
      const auto item    = list->TryCall<"get_Item", decay_binding::BuffData*>(index);
      auto       element = il2cpp::GcHandle::Strong(item ? item.value : nullptr);
      auto*      buff    = element.Get<decay_binding::BuffData>();
      if (!buff)
        return false;
      const auto id = buff->TryId();
      if (!id)
        return false;
      const auto slot = system_buffs::Slot(id.value, amplifiers, [&] {
        ++sample.seen;
        if (!mantis || !owner->AppliesTo(buff, mantis))
          return false;
        ++sample.eligible;
        return true;
      });
      if (!slot)
        continue;
      const auto                      value = buff->TryValue();
      hyperthermic_decay::Observation data{};
      if (!value || !clock.Populate(buff, data)) {
        // Never show a partial Beam total. Once we know the ID, a bad
        // amplifier cannot invalidate the selected ship's Actian effects.
        if (*slot < system_buffs::kAmplifiers)
          amplifiers = false;
        continue;
      }
      const auto rank = buff->TryRank();
      data.id         = id.value;
      data.value      = value.value;
      if (rank)
        data.rank = rank.value;
      observations.push_back(data);
      sources[*slot] = std::move(element);
    }
    return true;
  }

  void ReadShipBuffs(FleetPlayerData* selected, system_buffs::Display& display,
                     hyperthermic_decay_hud::BuffRoots& sources, BuffClock& clock)
  {
    auto* manager = manager_root.Get<decay_binding::Manager>();
    auto  root    = manager && selected ? manager->ShipBuffs(selected) : il2cpp::GcHandle{};
    auto* list    = root.Get<decay_binding::BuffList>();
    if (!list)
      return;
    const auto count = list->TryCall<"get_Count", int32_t>();
    if (!count || count.value <= 0)
      return;
    for (int32_t i = 0; i < count.value; ++i) {
      const auto item    = list->TryCall<"get_Item", decay_binding::BuffData*>(i);
      auto       element = il2cpp::GcHandle::Strong(item ? item.value : nullptr);
      auto*      buff    = element.Get<decay_binding::BuffData>();
      if (!buff)
        continue;
      const auto id = buff->TryId();
      if (!id || system_buffs::MantisSlot(id.value) || hyperthermic_decay::FindBuff(id.value))
        continue;
      hyperthermic_decay::Observation data{};
      data.id = id.value;
      if (!clock.Populate(buff, data) || data.expired)
        continue;
      const auto value = buff->TryValue();
      if (value)
        data.value = value.value;
      const auto rank = buff->TryRank();
      if (rank)
        data.rank = rank.value;
      if (display.AddShipBuff(data))
        sources.emplace_back(std::move(element));
    }
  }

  bool ShowAbilities(FleetPlayerData* selected, bool logging)
  {
    using Timers = decay_binding::AbilityTimers;
    using Type   = StatusEffectType;
    abilities.clear();
    auto*      panel    = selected ? Timers::FromFleetBar() : nullptr;
    const bool matching = unity::Alive(panel) && panel->Context() == selected;
    bool       readable = true;
    ability_types.entries.clear();
    size_t listed = 0, displayed = 0;
    if (matching)
      readable = panel->VisitDisplayed([&](Type type, bool debuff) {
        ++displayed;
        ability_types.Add(type, Type::MirrorUniverseTimer, debuff);
      });
    if (selected && !Timers::VisitFleet(selected, [&](Type type) {
          ++listed;
          ability_types.Add(type, Type::MirrorUniverseTimer);
        }))
      readable = false;

    // Ask the selected fleet for the live object, even if this type was
    // discovered on the panel. Its record may have changed since binding.
    decay_binding::AbilitySettings* settings = nullptr;
    std::string                     skipped;
    for (const auto& [type, group] : ability_types.entries) {
      il2cpp::GcHandle effect;
      const auto       ticks = selected->TryActiveStatusTicks(type, &effect);
      if (!ticks)
        readable = false;
      if (!effect) {
        if (logging)
          skipped += std::format(" {}:{}", static_cast<int>(type), ticks ? "inactive" : "unreadable");
        continue;
      }
      bool debuff = group.value_or(false);
      if (!group) {
        if (!settings) {
          auto* managed = hud.ManageShipTimers();
          settings      = unity::Alive(managed) ? managed->Settings() : nullptr;
          if (!unity::Alive(settings) && unity::Alive(panel))
            settings = panel->Settings();
        }
        const auto category = unity::Alive(settings)
                                  ? settings->Category(type)
                                  : il2cpp::CallResult<std::optional<decay_binding::AbilityCategory>>{};
        if (!category)
          readable = false;
        if (!category || !category.value) {
          if (logging)
            skipped += std::format(" {}:{}", static_cast<int>(type), category ? "no_style" : "settings_unavailable");
          continue;
        }
        debuff = *category.value == decay_binding::AbilityCategory::Debuff;
      }
      abilities.push_back({type, debuff, system_buffs::AbilitySeconds(ticks.value), std::move(effect)});
    }
    auto result = hud.ShowAbilities(abilities, panel);
    if (logging) {
      std::string types;
      for (const auto& item : abilities)
        types += std::format("{}{}{}", types.empty() ? "" : ",", item.debuff ? "-" : "+", static_cast<int>(item.type));
      auto state =
          std::format("selected={} fleet_index={} hull={} panel_match={} panel_count={} fleet_count={} readable={} "
                      "types={} shown={} panel_templates={} missing_templates={} skipped={}",
                      selected != nullptr, selected ? selected->Index() : -1, selected ? selected->HullId() : 0,
                      matching, displayed, listed, readable, types.empty() ? "none" : types, result.shown,
                      result.from_panel, result.missing, skipped.empty() ? "none" : skipped);
      if (last_abilities != state) {
        spdlog::info("[SystemBuffs] abilities {}", state);
        for (const auto& item : abilities)
          spdlog::info("[SystemBuffs] type={} remaining_s={}", static_cast<int>(item.type), item.seconds);
        last_abilities = std::move(state);
      }
    } else {
      last_abilities.clear();
    }
    const bool ready = result.shown == abilities.size() && readable;
    abilities.clear();
    return ready;
  }

  void Trace(const hyperthermic_decay::Rows& rows, spdlog::level::level_enum level)
  {
    if (previous && hyperthermic_decay::SameNativeSnapshot(*previous, rows))
      return;
    for (size_t index = 0; index < rows.entries.size(); ++index) {
      const auto& after  = rows.entries[index];
      const auto* before = previous && previous->entries[index] ? &*previous->entries[index] : nullptr;
      if (!after) {
        if (before)
          spdlog::log(level, "[HyperthermicDecay] event=removed level={}", before->hostileLevel);
        continue;
      }
      const auto& observation = after->observation;
      if (before && before->occurrences == after->occurrences
          && hyperthermic_decay::SameNativeObservation(before->observation, observation))
        continue;
      const char* event = !previous ? "baseline" : !before ? "added" : "updated";
      if (!hyperthermic_decay::IsActive(observation))
        event = "expired";
      else if (before && before->observation.expiryTicks && observation.expiryTicks
               && *observation.expiryTicks > *before->observation.expiryTicks)
        event = "expiry_extended";
      const auto number = [](auto value) { return value ? std::to_string(*value) : "unavailable"; };
      spdlog::log(level,
                  "[HyperthermicDecay] event={} level={} value={:.3f}% rank={} expires_ticks={} "
                  "previous_expires_ticks={} remaining_s={} observed_entries={}",
                  event, after->hostileLevel, observation.value * 100, number(observation.rank),
                  number(observation.expiryTicks), before ? number(before->observation.expiryTicks) : "none",
                  number(observation.remainingSeconds), after->occurrences);
    }
    const auto summary = hyperthermic_decay::SummarizeRows(rows);
    spdlog::log(level,
                "[HyperthermicDecay] active_levels={} contributing_levels={} decay={:.3f}% values_valid={} "
                "duplicate_entries={}",
                summary.active, summary.contributing, summary.decayPercent, summary.valuesValid, rows.duplicateEntries);
    previous = rows;
  }

  void Status(std::string_view state)
  {
    if (trace_level != spdlog::level::off && state != last_status) {
      spdlog::log(trace_level, "[SystemBuffs] status={}", state);
      last_status = state;
    }
  }

  void Clear()
  {
    hud.Clear();
    selected_mantis.reset();
    selected_fleet.Reset();
    selected_ship.reset();
    last_abilities.clear();
    abilities.clear();
    previous_mantis.reset();
    observations.clear();
    previous.reset();
    last_status = {};
    manager_root.Reset();
    next_update = {};
    in_system   = false;
  }

  void Update()
  {
    const auto& ui = Config::Get().ui;
    if (!ui.hyperthermic_decay_tracker && !ui.mantis_buff_tracker && !ui.ship_buff_tracker) {
      if (enabled) {
        Clear();
        next_context = {};
        enabled      = false;
      }
      return;
    }
    enabled        = true;
    const auto now = DecayClock::now();
    // Mod discovery checks scene context four times a second and samples buffs
    // once a second. Each visible native widget owns its normal game Update.
    if (now < next_context && (!in_system || now < next_update))
      return;
    next_context = now + std::chrono::milliseconds(250);
    if (Hub::CurrentSection() != SectionID::Navigation_System) {
      if (in_system)
        Clear();
      return;
    }
    in_system = true;

    auto*      fleets   = (ui.mantis_buff_tracker || ui.ship_buff_tracker) ? FleetsManager::Existing() : nullptr;
    auto*      selected = fleets ? fleets->GetSelectedFleetData() : nullptr;
    const bool is_mantis = ui.mantis_buff_tracker && selected && selected->HullId() == system_buffs::kMantisHull;
    auto*      tracked   = ui.ship_buff_tracker ? selected : nullptr;
    const auto instance  = (is_mantis || tracked) ? selected->ShipInstanceId() : std::nullopt;
    const auto ship      = is_mantis ? instance : std::nullopt;
    const auto identity  = tracked ? instance : std::nullopt;
    const bool switched  = tracked != selected_fleet.Get() || identity != selected_ship;
    if (now < next_update && ship == selected_mantis && !switched)
      return;
    if (switched) {
      last_abilities.clear();
      selected_ship  = identity;
      selected_fleet = il2cpp::GcHandle::Weak(tracked);
      hud.ShowAbilities({}, nullptr);
    }
    // Keep the original Beam debug trace. Mantis detail requires the Diagnostics switch.
    const bool logging = Config::Get().diagnostics.system_buffs && spdlog::should_log(spdlog::level::info);
    const bool debug   = ui.hyperthermic_decay_tracker && spdlog::should_log(spdlog::level::debug);
    const auto level   = logging ? spdlog::level::info : debug ? spdlog::level::debug : spdlog::level::off;
    if (trace_level != level) {
      trace_level = level;
      previous.reset();
      last_status = {};
    }
    if (logging && ui.mantis_buff_tracker && (last_status.empty() || selected_mantis != ship))
      spdlog::info("[Mantis] selected={}", ship.has_value());
    if (!logging || selected_mantis != ship)
      previous_mantis.reset();
    selected_mantis = ship;
    auto fleet      = il2cpp::GcHandle::Strong((ship || tracked) ? selected : nullptr);
    // Keep elapsed frame time from accumulating into a skipped countdown second.
    next_update = std::chrono::floor<std::chrono::seconds>(now) + std::chrono::seconds(1);
    if (!ui.hyperthermic_decay_tracker && !fleet) {
      hud.Hide();
      hud.ShowAbilities({}, nullptr);
      previous.reset();
      Status(ship ? "fleet_unavailable" : "waiting_for_mantis");
      return;
    }
    if (!hud.Prepare()) {
      previous.reset();
      previous_mantis.reset();
      Status("hud_unavailable");
      return;
    }
    // Active abilities do not depend on the automatic buff service or a loaded ship model.
    const bool abilities_ready =
        ShowAbilities(tracked ? fleet.Get<FleetPlayerData>() : nullptr, logging && ui.ship_buff_tracker);
    MantisTrace                       sample;
    hyperthermic_decay_hud::BuffRoots sources(system_buffs::kSlots);
    system_buffs::Display             display;
    if (!ui.hyperthermic_decay_tracker)
      previous.reset();
    auto* mantis     = ship ? fleet.Get<FleetPlayerData>() : nullptr;
    bool  amplifiers = ui.hyperthermic_decay_tracker;
    BuffClock clock;
    if (!Read(amplifiers, mantis, sources, sample, clock)) {
      // Hide only the automatic-buff icons. The fleet status above is independent.
      hud.Hide();
      Status("buff_list_unavailable");
      previous.reset();
      previous_mantis.reset();
      return;
    }
    if (amplifiers) {
      const auto canonical = hyperthermic_decay::CanonicalRows(observations);
      if (logging || debug)
        Trace(canonical, level);
      display.AddAmplifiers(canonical);
    } else {
      previous.reset();
    }
    if (mantis)
      display.AddMantis(observations);
    if (logging && mantis) {
      for (size_t i = 0; i < sample.expiry.size(); ++i) {
        const auto& entry = display.entries[system_buffs::kAmplifiers + i];
        if (entry)
          sample.expiry[i] = *entry->expiryTicks;
      }
      if (sample != previous_mantis) {
        spdlog::info("[Mantis] seen={} eligible={} expiry_ticks attacks={} chance={} damage={}", sample.seen,
                     sample.eligible, sample.expiry[0], sample.expiry[1], sample.expiry[2]);
        previous_mantis = sample;
      }
    }
    if (tracked && instance && fleet)
      ReadShipBuffs(fleet.Get<FleetPlayerData>(), display, sources, clock);
    const bool ready = hud.Show(display, sources);
    Status(!ready || !abilities_ready                     ? "widgets_unavailable"
           : ui.hyperthermic_decay_tracker && !amplifiers ? "amplifiers_unavailable"
                                                          : "ready");
  }
};

// Runtime-owned UI roots must not be released by a static destructor after
// IL2CPP shutdown. Disabled sessions never allocate this owner or touch game data.
BuffTracker* buff_tracker = nullptr;

void HyperthermicDecayFrame()
{
  const auto& ui = Config::Get().ui;
  if (!buff_tracker && !ui.hyperthermic_decay_tracker && !ui.mantis_buff_tracker && !ui.ship_buff_tracker)
    return;
  if (!buff_tracker)
    buff_tracker = new BuffTracker;
  buff_tracker->Update();
}
} // namespace

const Feature kHyperthermicDecay{"HyperthermicDecay", nullptr, nullptr, HyperthermicDecayFrame};
