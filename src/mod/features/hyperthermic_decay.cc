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

// Timing is opt-in and covers the mod's work on the main thread. The native
// widgets also receive Unity updates outside these samples.
struct BuffWork {
  bool    logging;
  int32_t player_count{-1}, ship_count{-1}, auto_mantis{-1};
  size_t  fleet_count{}, panel_count{}, verified{}, created{};
  bool    reused{}, duplicate{};
  int64_t abilities_us{}, icons_us{}, player_us{}, ship_us{}, widgets_us{};

  DecayClock::time_point Start() const
  { return logging ? DecayClock::now() : DecayClock::time_point{}; }
  int64_t Elapsed(DecayClock::time_point start) const
  { return logging ? std::chrono::duration_cast<std::chrono::microseconds>(DecayClock::now() - start).count() : 0; }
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
  il2cpp::GcHandle                             manager_root, player_list;
  system_buffs::PlayerBuffIndex                player_index;
  DecayClock::time_point                       next_comparison{};
  uint32_t                                     samples{};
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
            BuffClock& clock, DecayClock::time_point now, BuffWork& work)
  {
    observations.clear();
    const auto current = decay_binding::TryCurrentManager();
    auto*      owner   = current ? current.value : nullptr;
    if (owner != manager_root.Get()) {
      previous.reset();
      player_list.Reset();
      player_index.Invalidate();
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
    work.player_count  = count.value;
    const auto version = decay_binding::BuffListRevision(list);
    work.reused        = player_index.Current(player_list.Get() == list, version, count.value, now);
    if (!work.reused) {
      // The list is rooted for this entire traversal. Only matched entries
      // need their own handles for the UI. Cache no managed record pointers.
      if (!player_index.Rebuild(version, count.value, now, [&](int32_t index) -> std::optional<int64_t> {
            const auto item = list->TryCall<"get_Item", decay_binding::BuffData*>(index);
            if (!item || !item.value)
              return {};
            const auto id = item.value->TryId();
            if (!id)
              return {};
            return id.value;
          }))
        return false;
      player_list = il2cpp::GcHandle::Weak(list);
    }
    for (const auto& match : player_index.matches) {
      const auto item    = list->TryCall<"get_Item", decay_binding::BuffData*>(match.index);
      auto       element = il2cpp::GcHandle::Strong(item ? item.value : nullptr);
      auto*      buff    = element.Get<decay_binding::BuffData>();
      if (!buff)
        return false;
      const auto id = buff->TryId();
      if (!id || id.value != match.id)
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
      if (sources[*slot])
        work.duplicate = true;
      sources[*slot] = std::move(element);
    }
    return !version || decay_binding::BuffListRevision(list) == version;
  }

  void ReadShipBuffs(FleetPlayerData* selected, system_buffs::Display& display,
                     hyperthermic_decay_hud::BuffRoots& sources, BuffClock& clock, BuffWork& work)
  {
    auto* manager = manager_root.Get<decay_binding::Manager>();
    auto  root    = manager && selected ? manager->ShipBuffs(selected) : il2cpp::GcHandle{};
    auto* list    = root.Get<decay_binding::BuffList>();
    if (!list)
      return;
    const auto count = list->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0)
      return;
    work.ship_count  = count.value;
    work.auto_mantis = 0;
    for (int32_t i = 0; i < count.value; ++i) {
      const auto item    = list->TryCall<"get_Item", decay_binding::BuffData*>(i);
      auto       element = il2cpp::GcHandle::Strong(item ? item.value : nullptr);
      auto*      buff    = element.Get<decay_binding::BuffData>();
      const auto id      = buff ? buff->TryId() : il2cpp::CallResult<int64_t>{};
      if (!id) {
        work.auto_mantis = -1;
        continue;
      }
      if (hyperthermic_decay::FindBuff(id.value))
        continue;
      if (auto slot = system_buffs::MantisSlot(id.value)) {
        work.auto_mantis |= 1 << *slot;
        continue;
      }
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

  bool ShowAbilities(FleetPlayerData* selected, bool logging, BuffWork& work)
  {
    const auto start = work.Start();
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
    work.fleet_count  = listed;
    work.panel_count  = displayed;
    work.verified     = ability_types.entries.size();
    work.abilities_us = work.Elapsed(start);
    const auto icons  = work.Start();
    auto result = hud.ShowAbilities(abilities, panel);
    work.icons_us     = work.Elapsed(icons);
    work.created      = result.created;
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

  // Compare direct lookups with the displayed source in the same frame.
  // Empty/empty samples are counted separately from actual matches. This
  // never supplies widget data or changes a selection.
  void CompareLookups(const BuffWork& work, const hyperthermic_decay_hud::BuffRoots& sources, bool amplifiers,
                      FleetPlayerData* mantis)
  {
    auto* manager = manager_root.Get<decay_binding::Manager>();
    if (!manager || work.player_count < 0 || (!amplifiers && !mantis))
      return;
    size_t     queries{}, expected{}, found{}, differences{}, errors{};
    const auto start = work.Start();
    auto       check = [&](size_t slot, int64_t id, bool actian) {
      ++queries;
      auto* reference = sources[slot].Get();
      expected += reference != nullptr;
      const auto result = manager->TryUserBuff(id);
      if (!result) {
        ++errors;
        return;
      }
      auto  root = il2cpp::GcHandle::Strong(result.value);
      auto* buff = root.Get<decay_binding::BuffData>();
      if (result.value && !buff) {
        ++errors;
        return;
      }
      if (buff && actian && !manager->AppliesTo(buff, mantis))
        buff = nullptr;
      found += buff != nullptr;
      differences += reference != buff;
    };
    if (amplifiers)
      for (size_t i = 0; i < system_buffs::kAmplifiers; ++i)
        check(i, hyperthermic_decay::kBuffDefinitions[i].id, false);
    if (mantis)
      for (size_t i = 0; i < system_buffs::kMantisEffects.size(); ++i)
        check(system_buffs::kAmplifiers + i, system_buffs::kMantisEffects[i].id, true);
    const auto elapsed = work.Elapsed(start);
    spdlog::info("[SystemBuffs] compare queries={} expected={} found={} different_objects={} errors={} duplicate={} "
                 "by_id_us={} player_us={} reused={}",
                 queries, expected, found, differences, errors, work.duplicate, elapsed, work.player_us, work.reused);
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
    player_list.Reset();
    player_index.Invalidate();
    next_comparison = {};
    samples         = 0;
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
    const bool mantis_changed = ship != selected_mantis;
    if (now < next_update && !mantis_changed && !switched)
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
    BuffWork   work{logging};
    if (!logging) {
      samples         = 0;
      next_comparison = {};
    }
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
    const auto prepare_start = work.Start();
    if (!hud.Prepare()) {
      previous.reset();
      previous_mantis.reset();
      Status("hud_unavailable");
      return;
    }
    const auto prepare_us = work.Elapsed(prepare_start);
    // Active abilities do not depend on the automatic buff service or a loaded ship model.
    const bool abilities_ready =
        ShowAbilities(tracked ? fleet.Get<FleetPlayerData>() : nullptr, logging && ui.ship_buff_tracker, work);
    MantisTrace                       sample;
    hyperthermic_decay_hud::BuffRoots sources(system_buffs::kSlots);
    system_buffs::Display             display;
    if (!ui.hyperthermic_decay_tracker)
      previous.reset();
    auto* mantis     = ship ? fleet.Get<FleetPlayerData>() : nullptr;
    bool  amplifiers = ui.hyperthermic_decay_tracker;
    BuffClock clock;
    const auto player_start = work.Start();
    if (!Read(amplifiers, mantis, sources, sample, clock, now, work)) {
      player_index.Invalidate();
      player_list.Reset();
      // Hide only the automatic-buff icons. The fleet status above is independent.
      hud.Hide();
      Status("buff_list_unavailable");
      previous.reset();
      previous_mantis.reset();
      return;
    }
    work.player_us = work.Elapsed(player_start);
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
    const auto ship_start = work.Start();
    if (tracked && instance && fleet)
      ReadShipBuffs(fleet.Get<FleetPlayerData>(), display, sources, clock, work);
    work.ship_us                                         = work.Elapsed(ship_start);
    const auto                              widget_start = work.Start();
    hyperthermic_decay_hud::Hud::WidgetWork widgets;
    const bool                              ready = hud.Show(display, sources, widgets);
    if (logging) {
      work.widgets_us    = work.Elapsed(widget_start);
      const auto elapsed = work.Elapsed(now);
      const bool compare = work.player_count >= 0 && (now >= next_comparison || (mantis_changed && mantis));
      // Capture a short burst for warm/cold comparisons, then settle down.
      ++samples;
      if (samples <= 15 || switched || mantis_changed || compare || samples % 30 == 0 || work.created || widgets.created
          || widgets.rebound || elapsed >= 2'000) {
        int eligible = 0;
        for (size_t i = 0; i < system_buffs::kMantisEffects.size(); ++i)
          if (sources[system_buffs::kAmplifiers + i])
            eligible |= 1 << i;
        spdlog::info(
            "[SystemBuffs] sample n={} switched={} fleet={} panel={} verified={} player={} reuse={} indexed={} "
            "ship={} mantis={} auto_mantis={} icons_created={} rings_created={} rings_bound={} "
            "prepare_us={} abilities_us={} icons_us={} player_us={} ship_us={} rings_us={} total_us={}",
            samples, switched || mantis_changed, work.fleet_count, work.panel_count, work.verified, work.player_count,
            work.reused, work.player_count >= 0 ? player_index.matches.size() : 0, work.ship_count,
            mantis ? eligible : -1, mantis ? work.auto_mantis : -1, work.created, widgets.created, widgets.rebound,
            prepare_us, work.abilities_us, work.icons_us, work.player_us, work.ship_us, work.widgets_us, elapsed);
      }
      if (compare) {
        next_comparison = now + std::chrono::seconds(15);
        CompareLookups(work, sources, amplifiers, mantis);
      }
    }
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
