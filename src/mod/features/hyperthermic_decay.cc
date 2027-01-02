// Ship effects, ability cooldowns, Hyperthermic Decay and Mantis buffs share a System HUD.
// Native effect widgets retain their own rings and click details.
#include "config.h"
#include "features/dock_timer_state.h"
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
    std::string_view                                         source;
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
  system_buffs::FrameWindow                    frames;
  bool                                         was_targeting{};
  std::optional<int64_t>                       selected_mantis;
  il2cpp::GcHandle                             selected_fleet;
  std::optional<int64_t>                       selected_ship;
  system_buffs::AbilityTypes<StatusEffectType> ability_types;
  std::vector<hyperthermic_decay_hud::Ability> abilities;
  std::string                                  last_abilities;
  system_buffs::Cooldowns                      cooldowns;
  std::string                                  last_cooldowns;
  bool                                         enabled = false, in_system = false;

  BuffTracker()
  { observations.reserve(system_buffs::kSlots); }

  void ResolveManager()
  {
    const auto current = decay_binding::TryCurrentManager();
    auto*      owner   = current ? current.value : nullptr;
    if (owner != manager_root.Get()) {
      previous.reset();
      player_list.Reset();
      player_index.Invalidate();
      manager_root = il2cpp::GcHandle::Strong(owner);
    }
  }

  bool ReadPlayerBuffs(bool& amplifiers, FleetPlayerData* mantis, hyperthermic_decay_hud::BuffRoots& sources,
                       MantisTrace& sample, BuffClock& clock, DecayClock::time_point now, BuffWork& work)
  {
    observations.clear();
    if (!amplifiers && !mantis)
      return true;
    auto* owner = manager_root.Get<decay_binding::Manager>();
    if (!owner)
      return false;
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
      // The selected ship's automatic list normally supplies the Actian entries.
      if (!mantis && system_buffs::MantisSlot(match.id))
        continue;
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

  bool ReadShipBuffs(FleetPlayerData* selected, bool generic, bool mantis, system_buffs::Display& display,
                     hyperthermic_decay_hud::BuffRoots& sources, BuffClock& clock, BuffWork& work)
  {
    auto* manager = manager_root.Get<decay_binding::Manager>();
    auto  root    = manager && selected ? manager->ShipBuffs(selected) : il2cpp::GcHandle{};
    auto* list    = root.Get<decay_binding::BuffList>();
    if (!list)
      return false;
    const auto count = list->TryCall<"get_Count", int32_t>();
    if (!count || count.value < 0)
      return false;
    bool readable = true;
    work.ship_count  = count.value;
    work.auto_mantis = 0;
    const auto version = decay_binding::BuffListRevision(list);
    for (int32_t i = 0; i < count.value; ++i) {
      const auto item    = list->TryCall<"get_Item", decay_binding::BuffData*>(i);
      auto       element = il2cpp::GcHandle::Strong(item ? item.value : nullptr);
      auto*      buff    = element.Get<decay_binding::BuffData>();
      const auto id      = buff ? buff->TryId() : il2cpp::CallResult<int64_t>{};
      if (!id) {
        readable = false;
        work.auto_mantis = -1;
        continue;
      }
      if (hyperthermic_decay::FindBuff(id.value))
        continue;
      const auto slot = system_buffs::MantisSlot(id.value);
      if (slot ? !mantis : !generic)
        continue;
      hyperthermic_decay::Observation data{};
      data.id = id.value;
      if (!clock.Populate(buff, data) || (slot && (!data.expiryTicks || !data.remainingSeconds))) {
        if (slot)
          work.auto_mantis = -1;
        else
          readable = false;
        continue;
      }
      const auto value = buff->TryValue();
      if (value)
        data.value = value.value;
      const auto rank = buff->TryRank();
      if (rank)
        data.rank = rank.value;
      if (slot) {
        if (work.auto_mantis >= 0)
          work.auto_mantis |= system_buffs::MantisBit(*slot);
        if (sources[*slot])
          work.duplicate = true;
        display.SetMantis(*slot, data);
        sources[*slot] = std::move(element);
      } else if (display.AddShipBuff(data)) {
        sources.emplace_back(std::move(element));
      }
    }
    if (version && decay_binding::BuffListRevision(list) != version) {
      work.auto_mantis = -1;
      display.entries.resize(system_buffs::kSlots);
      sources.resize(system_buffs::kSlots);
      return false;
    }
    return readable;
  }

  bool ShowAbilities(FleetPlayerData* selected, ShipActionPanelLocalViewController* actions, bool logging, BuffWork& work)
  {
    const auto start = work.Start();
    using Timers = decay_binding::AbilityTimers;
    using Type   = StatusEffectType;
    abilities.clear();
    auto*      panel    = selected ? Timers::FromActions(actions) : nullptr;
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

  bool ShowCooldowns(FleetPlayerData* fleet, ShipActionPanelLocalViewController* actions, bool targeting,
                     DecayClock::time_point now, bool logging)
  {
    const auto                  ship = fleet ? selected_ship : std::nullopt;
    decay_binding::CooldownRead read;
    if (cooldowns.Begin(ship, targeting, now)) {
      const auto shared = dock_timer::SelectedCooldowns(fleet, *ship);
      read = decay_binding::VisitCooldowns(
          actions, fleet, *ship,
          [&](int64_t id, size_t slot, int64_t ticks, bool infinite) { cooldowns.Add(id, slot, ticks, infinite); },
          [&](int64_t id) { return shared.Remaining(id); });
      if (!read.error.empty())
        cooldowns.entries.clear();
    }
    const auto result = hud.ShowCooldowns(cooldowns, targeting ? nullptr : actions);
    if (logging) {
      std::string state = std::format("selected={} targeting={} scanned={} shown={} native_icons={} timers={} "
                                      "failed={} blocked={} reused={}",
                                      ship.has_value(), targeting, read.scanned, result.shown, result.native_icons,
                                      read.timers, read.failed, read.error.empty() ? "none" : read.error, read.reused);
      for (const auto& entry : cooldowns.entries)
        state += std::format(" ability={}", entry.ability);
      if (state != last_cooldowns) {
        spdlog::info("[SystemBuffs] cooldowns {}", state);
        for (const auto& entry : cooldowns.entries)
          spdlog::info("[SystemBuffs] ability={} remaining_s={}", entry.ability,
                       system_buffs::AbilitySeconds(entry.remaining));
        last_cooldowns = std::move(state);
      }
    } else {
      last_cooldowns.clear();
    }
    return read.Complete() && result.shown == cooldowns.entries.size();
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
    if (!manager || (!amplifiers && !mantis))
      return;
    size_t     queries{}, expected{}, found{}, differences{}, expiry_differences{}, errors{};
    const auto start = work.Start();
    auto       check = [&](size_t slot, int64_t id, bool actian) {
      ++queries;
      auto* reference = sources[slot].Get<decay_binding::BuffData>();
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
      if (actian && reference && buff && reference != buff) {
        const auto a = reference->TryExpiryTicks();
        const auto b = buff->TryExpiryTicks();
        if (!a || !b)
          ++errors;
        else
          expiry_differences += a.value != b.value;
      }
    };
    if (amplifiers)
      for (size_t i = 0; i < system_buffs::kAmplifiers; ++i)
        check(i, hyperthermic_decay::kBuffDefinitions[i].id, false);
    if (mantis)
      for (size_t i = 0; i < system_buffs::kMantisEffects.size(); ++i)
        check(system_buffs::kAmplifiers + i, system_buffs::kMantisEffects[i].id, true);
    const auto elapsed = work.Elapsed(start);
    spdlog::info("[SystemBuffs] compare queries={} expected={} found={} different_objects={} errors={} duplicate={} "
                 "by_id_us={} player_us={} reused={} mantis_expiry_diffs={}",
                 queries, expected, found, differences, errors, work.duplicate, elapsed, work.player_us, work.reused,
                 expiry_differences);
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
    cooldowns = {};
    last_cooldowns.clear();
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
    frames          = {};
    was_targeting   = false;
    next_update = {};
    in_system   = false;
  }

  void TraceFrame(DecayClock::time_point now)
  {
    frames.Tick(unity::Time::frameCount(), now, [](const auto& mark, const auto& us) {
      spdlog::info("[SystemBuffs] frames n={} event={} frame={} before_us={},{},{} frame_us={} after_us={},{}",
                   mark.sample, mark.event, mark.frame, us[0], us[1], us[2], us[3], us[4], us[5]);
    });
  }

  void Update()
  {
    const auto& ui = Config::Get().ui;
    const bool track_ship = ui.ship_buff_tracker || ui.ship_ability_cooldowns;
    if (!ui.hyperthermic_decay_tracker && !ui.mantis_buff_tracker && !track_ship) {
      if (enabled) {
        Clear();
        next_context = {};
        enabled      = false;
      }
      return;
    }
    enabled        = true;
    const auto now = DecayClock::now();
    const bool logging = Config::Get().diagnostics.system_buffs && spdlog::should_log(spdlog::level::info);
    if (logging && in_system)
      TraceFrame(now);
    else if (frames.frame >= 0)
      frames = {};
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
    if (logging && !in_system)
      TraceFrame(now);
    in_system = true;

    auto*      fleets   = (ui.mantis_buff_tracker || track_ship) ? FleetsManager::Existing() : nullptr;
    auto*      selected = fleets ? fleets->GetSelectedFleetData() : nullptr;
    const bool is_mantis = ui.mantis_buff_tracker && selected && selected->HullId() == system_buffs::kMantisHull;
    auto*      tracked   = track_ship ? selected : nullptr;
    const auto instance  = (is_mantis || tracked) ? selected->ShipInstanceId() : std::nullopt;
    const auto ship      = is_mantis ? instance : std::nullopt;
    const auto identity  = tracked ? instance : std::nullopt;
    const bool switched  = tracked != selected_fleet.Get() || identity != selected_ship;
    const bool mantis_changed = ship != selected_mantis;
    if (now < next_update && !mantis_changed && !switched)
      return;
    if (switched) {
      last_abilities.clear();
      cooldowns = {};
      last_cooldowns.clear();
      hud.ClearCooldowns();
      selected_ship  = identity;
      selected_fleet = il2cpp::GcHandle::Weak(tracked);
      hud.ShowAbilities({}, nullptr);
    }
    // Keep the original Beam debug trace. Mantis detail requires the Diagnostics switch.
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
      hud.ClearCooldowns();
      cooldowns = {};
      previous.reset();
      Status(ship ? "fleet_unavailable" : "waiting_for_mantis");
      return;
    }
    const auto prepare_start = work.Start();
    const bool targeting      = navigation_hud::TargetVisible(int32_t(SectionID::Navigation_System));
    const bool target_changed = targeting != was_targeting;
    was_targeting             = targeting;
    const float crest = ui.show_event_tracker && event_tracker::HasCrest(ui.event_tracker_skin, ui.event_tracker_artwork)
                            ? event_tracker::CrestSize(ui.event_tracker_style)
                            : 0.f;
    if (!hud.Prepare(targeting, crest, ui.event_tracker_style)) {
      cooldowns = {};
      if (logging && last_status != "hud_unavailable") {
        frames.Mark(++samples, "hud_unavailable");
        spdlog::info("[SystemBuffs] sample n={} event=hud_unavailable targeting={}", samples, targeting);
      }
      previous.reset();
      previous_mantis.reset();
      Status("hud_unavailable");
      return;
    }
    const auto prepare_us = work.Elapsed(prepare_start);
    // Active abilities do not depend on the automatic buff service or a loaded ship model.
    auto actions =
        tracked && fleet && (ui.ship_buff_tracker || !targeting) ? decay_binding::FleetActions() : il2cpp::GcHandle{};
    auto*      panel           = actions.Get<ShipActionPanelLocalViewController>();
    auto*      active          = ui.ship_buff_tracker ? fleet.Get<FleetPlayerData>() : nullptr;
    const bool abilities_ready = ShowAbilities(active, panel, logging && ui.ship_buff_tracker, work);
    MantisTrace                       sample;
    hyperthermic_decay_hud::BuffRoots sources(system_buffs::kSlots);
    system_buffs::Display             display;
    if (!ui.hyperthermic_decay_tracker)
      previous.reset();
    auto* mantis     = ship ? fleet.Get<FleetPlayerData>() : nullptr;
    bool  amplifiers = ui.hyperthermic_decay_tracker;
    BuffClock clock;
    if (amplifiers || mantis || active)
      ResolveManager();
    const auto ship_start = work.Start();
    const bool ship_ready =
        fleet && instance && (active || mantis)
        && ReadShipBuffs(fleet.Get<FleetPlayerData>(), active != nullptr, mantis != nullptr, display, sources, clock, work);
    work.ship_us        = work.Elapsed(ship_start);
    const bool fallback = system_buffs::NeedsMantisFallback(mantis != nullptr, work.auto_mantis);
    if (fallback) {
      // Never mix a partial ship list with a second snapshot of the player's effects.
      for (size_t i = system_buffs::kAmplifiers; i < system_buffs::kSlots; ++i) {
        display.entries[i].reset();
        sources[i].Reset();
      }
    }
    const auto player_start = work.Start();
    const bool player_ready =
        ReadPlayerBuffs(amplifiers, fallback ? mantis : nullptr, sources, sample, clock, now, work);
    if (!player_ready) {
      player_index.Invalidate();
      player_list.Reset();
      amplifiers = false;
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
    if (fallback && player_ready)
      display.AddMantis(observations);
    if (logging && mantis) {
      sample.source = !fallback ? "ship" : player_ready ? "player" : "unavailable";
      for (size_t i = 0; i < sample.expiry.size(); ++i) {
        const auto& entry = display.entries[system_buffs::kAmplifiers + i];
        if (!fallback && (work.auto_mantis & system_buffs::MantisBit(system_buffs::kAmplifiers + i)))
          ++sample.seen;
        if (entry) {
          if (!fallback)
            ++sample.eligible;
          sample.expiry[i] = *entry->expiryTicks;
        }
      }
      if (sample != previous_mantis) {
        spdlog::info("[Mantis] seen={} eligible={} expiry_ticks attacks={} chance={} damage={} source={}", sample.seen,
                     sample.eligible, sample.expiry[0], sample.expiry[1], sample.expiry[2], sample.source);
        previous_mantis = sample;
      }
    }
    const auto                              widget_start = work.Start();
    hyperthermic_decay_hud::Hud::WidgetWork widgets;
    const bool                              ready = hud.Show(display, sources, widgets);
    work.widgets_us                               = work.Elapsed(widget_start);
    const auto cooldown_start                     = work.Start();
    const bool cooldowns_ready = ShowCooldowns(ui.ship_ability_cooldowns ? fleet.Get<FleetPlayerData>() : nullptr,
                                               panel, targeting, now, logging && ui.ship_ability_cooldowns);
    if (logging) {
      const auto cooldown_us = work.Elapsed(cooldown_start);
      const auto elapsed = work.Elapsed(now);
      const bool compare = (amplifiers || (mantis && (!fallback || player_ready)))
                           && (now >= next_comparison || (mantis_changed && mantis));
      // Capture a short burst for warm/cold comparisons, then settle down.
      ++samples;
      const bool restored = last_status == "hud_unavailable";
      if (samples <= 15 || switched || mantis_changed || compare || samples % 30 == 0 || work.created || widgets.created
          || widgets.rebound || elapsed >= 2'000 || target_changed || restored) {
        int eligible = 0;
        for (size_t slot = system_buffs::kAmplifiers; slot < system_buffs::kSlots; ++slot)
          if (display.entries[slot])
            eligible |= system_buffs::MantisBit(slot);
        const auto event = restored                          ? "restored"
                           : switched || mantis_changed      ? "switch"
                           : work.created || widgets.created ? "create"
                           : widgets.rebound                 ? "refresh"
                           : target_changed                  ? (targeting ? "target_on" : "target_off")
                                                             : "steady";
        frames.Mark(samples, event);
        spdlog::info(
            "[SystemBuffs] sample n={} switched={} fleet={} panel={} verified={} player={} reuse={} indexed={} "
            "ship={} mantis={} auto_mantis={} icons_created={} rings_created={} rings_bound={} "
            "prepare_us={} abilities_us={} icons_us={} player_us={} ship_us={} rings_us={} cooldown_us={} "
            "total_us={} targeting={}",
            samples, switched || mantis_changed, work.fleet_count, work.panel_count, work.verified, work.player_count,
            work.reused, work.player_count >= 0 ? player_index.matches.size() : 0, work.ship_count,
            mantis ? eligible : -1, mantis ? work.auto_mantis : -1, work.created, widgets.created, widgets.rebound,
            prepare_us, work.abilities_us, work.icons_us, work.player_us, work.ship_us, work.widgets_us, cooldown_us,
            elapsed, targeting);
      }
      if (compare) {
        next_comparison = now + std::chrono::seconds(15);
        CompareLookups(work, sources, amplifiers, mantis);
      }
    }
    Status(!ready || !abilities_ready                     ? "widgets_unavailable"
           : !cooldowns_ready                             ? "cooldowns_unavailable"
           : active && !ship_ready                        ? "ship_list_unavailable"
           : !player_ready                                ? "buff_list_unavailable"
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
  if (!buff_tracker && !ui.hyperthermic_decay_tracker && !ui.mantis_buff_tracker && !ui.ship_buff_tracker
      && !ui.ship_ability_cooldowns)
    return;
  if (!buff_tracker)
    buff_tracker = new BuffTracker;
  buff_tracker->Update();
}
} // namespace

// The native widget snapshots localized details when bound. Refresh only the
// clicked System clone, without rebinding its ring or polling tooltip text.
bool RefreshSystemAbilityTooltip(il2cpp::Object* trigger)
{
  if (!buff_tracker || !buff_tracker->in_system || !Config::Get().ui.ship_buff_tracker)
    return false;
  const auto* icon = buff_tracker->hud.TooltipOwner(trigger);
  if (!icon)
    return false;
  auto* fleets   = FleetsManager::Existing();
  auto  fleet    = il2cpp::GcHandle::Strong(fleets ? fleets->GetSelectedFleetData() : nullptr);
  auto* selected = fleet.Get<FleetPlayerData>();
  return selected && selected == buff_tracker->selected_fleet.Get()
         && selected->ShipInstanceId() == buff_tracker->selected_ship && icon->RefreshTooltip(trigger, selected);
}

const Feature kHyperthermicDecay{"HyperthermicDecay", nullptr, nullptr, HyperthermicDecayFrame};
