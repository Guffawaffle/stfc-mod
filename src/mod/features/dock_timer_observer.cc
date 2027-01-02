// Fleet-wide timers, updated from service notifications independently of
// selection. Panel reads are opt-in comparisons and never supply dock data.
#include "game/dock_timer_observer.h"
#include "features/dock_timer_hud.h"
#include "features/dock_timer_state.h"
#include "features/features.h"

#include <spdlog/spdlog.h>

#include <bit>
#include <chrono>
#include <format>
#include <optional>

namespace dock_timer_observer
{
using namespace dock_timer;
namespace game   = dock_timer_binding;
namespace native = hyperthermic_decay_binding;

Pending           pending;
std::atomic<bool> enabled{};

struct Counts {
  size_t  batches{}, roster{}, owners{}, cooldowns{}, effects{}, scans{}, buffs{}, panels{}, comparisons{}, changed{};
  int64_t micros{};
};

char Letter(int32_t slot)
{ return slot >= 0 && slot < 26 ? static_cast<char>('A' + slot) : '?'; }

std::string Describe(const Sample& sample, int64_t now)
{
  if (!sample.valid)
    return "?";
  std::string result;
  for (const auto entry : sample.entries)
    result += std::format("{}{}:{}s", result.empty() ? "" : ",", entry.type, (entry.due - now) / 10000000);
  return result.empty() ? "-" : result;
}

auto Collect(Entries& entries)
{
  return [&](int64_t type, int64_t due, int64_t ability = 0) { Add(entries, type, due, ability); };
}

std::optional<Identity> Owner(FleetPlayerData* fleet)
{
  if (!fleet)
    return {};
  const auto slot = fleet->TryCall<"get_Index", int32_t()>();
  const auto id   = fleet->TryId();
  const auto ship = fleet->ShipInstanceId();
  if (!slot || slot.value < 0 || !id || id.value <= 0 || !ship)
    return {};
  return Identity{slot.value, id.value, *ship};
}

// Preserve the exact record behind each eligible deadline. A direct lookup by
// ID can return an expired duplicate. Weak candidates survive between batches,
// strong handles live only while the same records are tested across fleets.
struct BuffCandidate {
  Entry            timer;
  il2cpp::GcHandle record;
};
using BuffsForBatch = std::vector<BuffCandidate>;

struct BuffIndex {
  struct Match {
    int64_t          id;
    il2cpp::GcHandle record;
  };
  bool               valid{};
  std::vector<Match> matches;

  bool Rebuild(native::Manager* manager, Counts& counts)
  {
    matches.clear();
    if (!manager)
      return false;
    ++counts.scans;
    const auto buffs = manager->TryActiveBuffs();
    if (!buffs)
      return false;
    auto       version = native::BuffListRevision(buffs.value);
    const bool ok      = game::VisitList<native::BuffData>(buffs.value, [&](native::BuffData* buff) {
      ++counts.buffs;
      const auto expiry = buff->TryExpiryTicks();
      if (!expiry || !expiry.value)
        return expiry.succeeded;
      const auto id = buff->TryId();
      if (!id || hyperthermic_decay::FindBuff(id.value))
        return id.succeeded;
      if (!system_buffs::MantisSlot(id.value)) {
        const auto automatic = manager->TryCall<"IsAutoBuff", bool>(buff);
        if (!automatic || !automatic.value)
          return automatic.succeeded;
      }
      matches.push_back({id.value, il2cpp::GcHandle::Weak(buff)});
      return bool(matches.back().record);
    });
    return ok && (!version || native::BuffListRevision(buffs.value) == version);
  }

  bool Pin(int64_t now, BuffsForBatch& records) const
  {
    for (const auto& match : matches) {
      auto  root = il2cpp::GcHandle::Strong(match.record.Get());
      auto* buff = root.Get<native::BuffData>();
      if (!buff)
        return false;
      const auto id     = buff->TryId();
      const auto expiry = buff->TryExpiryTicks();
      if (!id || id.value != match.id || !expiry || !expiry.value)
        return false;
      const auto expired = buff->TryHasExpired();
      if (!expired)
        return false;
      const auto due = expired.value ? 0 : *expiry.value;
      if (due <= now && !system_buffs::MantisSlot(id.value))
        continue;
      const auto art = buff->TryCall<"get_ArtId", int64_t()>();
      records.push_back({{id.value, due, 0, art ? art.value : 0}, std::move(root)});
    }
    return true;
  }
};

bool FilterBuffs(native::Manager* manager, FleetPlayerData* fleet, const BuffsForBatch& records, int64_t now,
                 Entries& result)
{
  if (!manager)
    return false;
  for (const auto& candidate : records) {
    const auto& entry  = candidate.timer;
    const bool  mantis = system_buffs::MantisSlot(entry.type).has_value();
    if (mantis && fleet->HullId() != system_buffs::kMantisHull)
      continue;
    const auto applies = manager->TryAppliesTo(candidate.record.Get<native::BuffData>(), fleet);
    if (!applies)
      return false;
    if (applies.value)
      AddAutomatic(result, entry, mantis, now);
  }
  return true;
}
Sample NativeBuffs(native::Manager* manager, FleetPlayerData* fleet, int64_t now)
{
  Sample result;
  if (!manager)
    return result;
  auto root    = manager->ShipBuffs(fleet);
  result.valid = root && game::VisitList<native::BuffData>(root.Get<native::BuffList>(), [&](native::BuffData* buff) {
                   return game::VisitTimedBuff(buff, now, [&](int64_t id, int64_t due) {
                     const bool mantis = system_buffs::MantisSlot(id).has_value();
                     if (!hyperthermic_decay::FindBuff(id) && (!mantis || fleet->HullId() == system_buffs::kMantisHull))
                       AddAutomatic(result.entries, {id, due}, mantis, now);
                     return true;
                   });
                 });
  return result;
}

std::string_view CheckDisplayed(ShipActionPanelLocalViewController* panel, FleetPlayerData* selected,
                                const Sample& effects)
{
  auto* widget = native::AbilityTimers::FromActions(panel);
  if (!effects.valid || !unity::Alive(widget) || widget->Context() != selected)
    return "unknown";
  Entries    displayed;
  const bool read = widget->VisitDisplayed([&](StatusEffectType type, bool) {
    if (type != StatusEffectType::MirrorUniverseTimer)
      Add(displayed, static_cast<int32_t>(type), 0);
  });
  if (!read)
    return "unknown";
  if (!std::ranges::equal(effects.entries, displayed, {}, &Entry::type, &Entry::type))
    return "different";
  return displayed.empty() ? "empty" : "match";
}

struct Observer {
  Options                  options;
  Hud                      hud;
  bool                     resync{};
  Retry                    service, mounts;
  Retry::Clock::time_point recovery{Retry::Clock::time_point::max()};
  Retry::Clock::time_point sampleTime{};
  int64_t                  sampledAt{};
  std::vector<Dock>        docks;
  BuffIndex                candidates;
  Counts                   counts;
  uint32_t                 observed{};
  std::optional<Dock>      prior;
  bool                     verified{};

  int64_t Now() const
  {
    using Ticks = std::chrono::duration<int64_t, std::ratio<1, 10'000'000>>;
    return sampledAt + std::chrono::duration_cast<Ticks>(Retry::Clock::now() - sampleTime).count();
  }

  bool RefreshRoster(FleetsManager* fleets)
  {
    ++counts.roster;
    std::vector<Identity> roster;
    const bool            complete = game::Roster(fleets, [&](FleetPlayerData* fleet) {
      const auto occupied = fleet->TryCall<"get_HasShip", bool()>();
      if (!occupied || !occupied.value)
        return occupied.succeeded;
      const auto owner = Owner(fleet);
      if (!owner || std::ranges::find(roster, owner->slot, &Identity::slot) != roster.end())
        return false;
      roster.push_back(*owner);
      return true;
    });
    if (!complete)
      return false;
    std::erase_if(docks, [&](const Dock& dock) {
      if (std::ranges::find(roster, dock.owner) != roster.end())
        return false;
      if (prior && prior->owner == dock.owner)
        prior.reset();
      ++counts.changed;
      if (options.diagnostics)
        spdlog::info("[DockTimer] dock={} detached", Letter(dock.owner.slot));
      return true;
    });
    for (const auto owner : roster) {
      if (std::ranges::find(docks, owner, &Dock::owner) == docks.end())
        docks.emplace_back().Bind(owner);
    }
    return true;
  }

  void ComparePanel(ActivatedAbilityManager* abilities, native::Manager* buffs, FleetPlayerData* selected, int64_t now)
  {
    auto        root   = native::FleetActions();
    auto*       panel  = root.Get<ShipActionPanelLocalViewController>();
    const auto& before = *prior;
    auto        error  = native::CooldownOwnerError(panel, selected, before.owner.ship);
    if (!error.empty() || !abilities)
      return;
    ++counts.panels;
    Sample               live;
    std::vector<int64_t> ids;
    const auto           array = panel->TryAbilityIds();
    live.valid                 = array && game::CopyIds(reinterpret_cast<il2cpp::ArrayObject*>(array.value), ids)
                                 && game::VisitCooldowns(abilities, before.owner.ship, ids, now, Collect(live.entries),
                                                         counts.comparisons, panel);
    const auto automatic       = NativeBuffs(buffs, selected, now);
    const auto effects         = CheckDisplayed(panel, selected, before.effects);
    if (!native::CooldownOwnerError(panel, selected, before.owner.ship).empty())
      return;
    verified = live.valid && automatic.valid && effects != "unknown";
    spdlog::info("[DockTimer] compare dock={} first={} mapped={} panel_ids={} cooldown={} before={} panel={} "
                 "effects_types={} buffs={} prior_buffs={} native_buffs={}",
                 Letter(before.owner.slot), !before.selectedBefore, before.abilities.size(), ids.size(),
                 Compare(before.cooldowns, live, now), Describe(before.cooldowns, now), Describe(live, now), effects,
                 Compare(before.automatic, automatic, now), Describe(before.automatic, now), Describe(automatic, now));
  }

  std::string_view Read(Batch batch)
  {
    const bool logging        = options.diagnostics;
    const bool need_buffs     = options.buffs || logging;
    const bool need_cooldowns = options.cooldowns || logging;
    auto*      fleets         = FleetsManager::Existing();
    if (!unity::Alive(fleets) || !fleets->HasFleetService())
      return "fleet_service";
    if ((docks.empty() || (batch.signals & (Roster | Start))) && !RefreshRoster(fleets))
      return "roster";
    if (docks.empty())
      return "unoccupied";
    auto*      abilities = ActivatedAbilityManager::Existing();
    const auto clock     = native::TryServerTicks();
    if (!clock || !unity::Alive(abilities))
      return clock ? "manager" : "clock";
    const auto now         = clock.value;
    sampledAt              = now;
    sampleTime             = Retry::Clock::now();
    const auto current     = need_buffs ? native::TryCurrentManager() : il2cpp::CallResult<native::Manager*>{};
    auto*      buffs       = current && unity::Alive(current.value) ? current.value : nullptr;
    auto*      selected    = logging ? fleets->GetSelectedFleetData() : nullptr;
    const auto selected_id = Owner(selected);
    if (prior && selected_id != prior->owner)
      prior.reset();
    if (!prior && selected_id) {
      const auto dock = std::ranges::find(docks, *selected_id, &Dock::owner);
      if (dock != docks.end()) {
        // Save the pre-selection observation across a later BindDataContext.
        prior                = *dock;
        verified             = false;
        dock->selectedBefore = true;
      }
    }
    if (prior && !verified && (batch.signals & (Selection | Panel)))
      ComparePanel(abilities, buffs, selected, now);

    BuffsForBatch records;
    const bool    index = need_buffs && std::ranges::any_of(docks, [&](const Dock& dock) {
                         return Reads(batch, dock, !dock.sampled).automatic;
                          });
    if (index) {
      if ((batch.signals & (Buffs | Start)) || !candidates.valid || !candidates.Pin(now, records)) {
        records.clear();
        candidates.valid = candidates.Rebuild(buffs, counts) && candidates.Pin(now, records);
        batch.signals |= Buffs;
        if (logging)
          spdlog::info("[DockTimer] timed_auto_index={} valid={}", records.size(), candidates.valid);
      }
    }
    for (auto& dock : docks) {
      const bool fresh = !dock.sampled;
      auto       work  = Reads(batch, dock, fresh);
      work.cooldowns &= need_cooldowns;
      work.effects &= need_buffs;
      work.automatic &= need_buffs;
      const bool map =
          need_cooldowns
          && ((work.cooldowns && !dock.mapped) || (batch.signals & (Roster | Start | Skills | Activation)));
      if (!work.cooldowns && !work.effects && !work.automatic && !map)
        continue;
      auto* fleet = fleets->GetFleetPlayerData(dock.owner.slot);
      ++counts.owners;
      if (Owner(fleet) != dock.owner)
        return "owner_changed";

      bool changed = fresh;
      if (map) {
        std::vector<int64_t> ids;
        dock.mapped = game::AbilityIds(abilities, fleet, ids);
        if (!dock.mapped || ids != dock.abilities || !dock.cooldowns.valid)
          work.cooldowns = true;
        dock.abilities = std::move(ids);
      }
      if (work.cooldowns) {
        Entries    next;
        const bool read =
            dock.mapped
            && game::VisitCooldowns(abilities, dock.owner.ship, dock.abilities, now, Collect(next), counts.cooldowns);
        changed |= dock.cooldowns.Publish(std::move(next), read, batch.at);
      }
      if (work.effects) {
        ++counts.effects;
        Entries    next, metadata;
        const bool read = game::VisitEffects(abilities, fleet, dock.owner.fleet, now, Collect(next));
        const bool meta = !logging || game::VisitMetadata(abilities, dock.owner.fleet, now, Collect(metadata));
        changed |= dock.effects.Publish(std::move(next), read, batch.at);
        changed |= dock.metadata.Publish(std::move(metadata), meta);
      }
      if (work.automatic) {
        Entries    next;
        const bool read = candidates.valid && FilterBuffs(buffs, fleet, records, now, next);
        changed |= dock.automatic.Publish(std::move(next), read, batch.at);
      }
      dock.sampled = true;
      if (changed)
        ++counts.changed;
      if (changed && logging) {
        spdlog::info("[DockTimer] dock={} selected={} seen_selected={} ids={} cooldown={} effects={} metadata={} "
                     "auto={} cause={}",
                     Letter(dock.owner.slot), selected_id == dock.owner, dock.selectedBefore, dock.abilities.size(),
                     Describe(dock.cooldowns, now), Describe(dock.effects, now), Describe(dock.metadata, now),
                     Describe(dock.automatic, now), batch.signals);
      }
    }
    return {};
  }

  void Run(Batch batch)
  {
    if (resync)
      batch.signals |= Start;
    const auto start  = std::chrono::steady_clock::now();
    batch.at          = start;
    const auto before = counts;
    ++counts.batches;
    // Moving a stack for OPC or selecting a different ship can use the
    // existing deadlines. Diagnostics alone need the panel comparison.
    const auto layout      = Views | (options.diagnostics ? 0u : Selection);
    const bool update      = !sampledAt || (batch.signals & ~layout);
    const auto unavailable = update ? Read(batch) : std::string_view{};
    resync                 = !unavailable.empty();
    if (update) {
      service.Finish(start, !resync);
      recovery = resync ? Retry::Clock::time_point::max() : NextRecovery(docks, options);
    }
    if (resync) {
      hud.Clear();
      prior.reset();
    } else if (options.Visible()
               && (counts.changed != before.changed || (batch.signals & (Views | Roster | Start | Selection)))) {
      mounts.Finish(start, hud.Sync(docks, options, Now(), Owner));
    }
    if (!options.diagnostics)
      return;
    const auto us =
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    counts.micros += us;
    // Report initial signals, changes, comparisons and sparse cumulative totals
    // even if a busy system sends repeated identical notifications.
    if ((batch.signals & ~observed) || counts.changed != before.changed || counts.panels != before.panels
        || std::has_single_bit(counts.batches)) {
      if (!unavailable.empty())
        spdlog::info("[DockTimer] unavailable={} cause={}", unavailable, batch.signals);
      const bool ready = unavailable.empty();
      spdlog::info("[DockTimer] batch={} cause={} ready={} docks={} us={} total_us={} roster={} owners={} "
                   "cooldown_queries={} effect_reads={} scans={} scanned={} panels={} panel_queries={} changes={}",
                   counts.batches, batch.signals, ready, docks.size(), us, counts.micros, counts.roster, counts.owners,
                   counts.cooldowns, counts.effects, counts.scans, counts.buffs, counts.panels, counts.comparisons,
                   counts.changed);
    }
    observed |= batch.signals;
  }
};

// Explicit cleanup on disable and session reload. Never free managed handles
// in CRT static destruction after the game runtime has gone away.
Observer* active = nullptr;

void Reset()
{
  enabled.store(false);
  pending.Take();
  if (active)
    *active = {};
}

void Frame()
{
  const auto&       config    = Config::Get();
  const auto&       ui        = config.ui;
  static const bool fleet_bar = FeatureInstalled("OpcIndicators", false);
  const Options     requested{ui.ship_dock_buffs, ui.ship_dock_cooldowns, ui.fleet_hud_opc_eta,
                              config.diagnostics.dock_timers && spdlog::should_log(spdlog::level::info)};
  const auto        options = requested.WithFleetBar(fleet_bar);
  if (!options.Active()) {
    if (enabled.load()) {
      active->hud.Clear();
      Reset();
    }
    return;
  }
  if (!active)
    active = new Observer;
  auto& observer = *active;
  if (observer.options != options) {
    if (!options.Visible())
      observer.hud.Clear();
    const auto previous = observer.options;
    observer.options    = options;
    enabled.store(true);
    if (!options.diagnostics)
      observer.prior.reset();
    pending.Mark(previous.buffs != options.buffs || previous.cooldowns != options.cooldowns
                         || previous.diagnostics != options.diagnostics
                     ? Start
                     : Views);
  }
  auto       batch = pending.Take();
  const auto now   = Retry::Clock::now();
  if (observer.service.Take(now) || now >= observer.recovery)
    batch.signals |= Recover;
  if (options.Visible() && (TakeViewsChanged() || observer.mounts.Take(now)))
    batch.signals |= Views;
  if (!options.diagnostics)
    batch.signals &= ~Panel;
  if (!options.Visible())
    batch.signals &= ~Views;
  if (!options.diagnostics && !options.buffs)
    batch.signals &= ~(Buffs | FleetStatus | EffectEnd);
  if (!options.diagnostics && !options.cooldowns)
    batch.signals &= ~(Skills | CooldownEnd);
  if (batch.signals)
    observer.Run(batch);
  observer.hud.Advance();
}

// Hooks never walk a list. Some notifications precede a dictionary erase,
// and several can belong to a single response. Drain after the game returns.
void Notice(Signal reason)
{
  if (enabled.load())
    pending.Mark(reason);
}

using game::AbilityEvents;
using game::AbilityService;
using game::BuffEvents;
using game::Ref;

void ActivationHook(auto original, AbilityService* service, Ref* data)
{
  original(service, data);
  Notice(Activation);
}
void SkillsHook(auto original, AbilityService* service, Ref* data)
{
  original(service, data);
  Notice(Skills);
}
void RosterHook(auto original, FleetService* service, Ref* data)
{
  original(service, data);
  Notice(Roster);
}
bool ShipHook(auto original, FleetPlayerData* fleet, Ref* ship)
{
  const bool changed = original(fleet, ship);
  if (changed)
    Notice(Roster);
  return changed;
}
bool StatusHook(auto original, FleetPlayerData* fleet, Ref* effects, AbilityService* service, int64_t fleet_id)
{
  const bool changed = original(fleet, effects, service, fleet_id);
  if (enabled.load())
    pending.Status(fleet_id);
  return changed;
}
void BuffsHook(auto original, BuffEvents* events)
{
  original(events);
  Notice(Buffs);
}
// The client enqueues these changes only for actual expirations and removals.
// Its later delegate dispatchers cannot be safely detoured on Windows 283.
void CooldownEndHook(auto original, AbilityEvents* events, Ref* cooldown)
{
  original(events, cooldown);
  Notice(CooldownEnd);
}
void EffectEndHook(auto original, AbilityEvents* events, StatusEffect* effect)
{
  original(events, effect);
  Notice(EffectEnd);
}
void LegacyEndHook(auto original, StatusEffect* effect, Ref* owner)
{
  original(effect, owner);
  Notice(EffectEnd);
}
void SelectionHook(auto original, FleetBarViewController* widget, FleetPlayerData* fleet)
{
  original(widget, fleet);
  Notice(Selection);
}
void PanelHook(auto original, ShipActionPanelLocalViewController* panel, Ref* provider, Ref* context)
{
  original(panel, provider, context);
  Notice(Panel);
}

bool Install()
{
  il2cpp::HookSet hooks("DockTimers");
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(AbilityService::Class::Method<void(Ref*)>("ApplyAbilityActivationData")),
                  ActivationHook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(AbilityService::Class::Method<void(Ref*)>("ApplyFleetSkillsData")),
                  SkillsHook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(FleetService::Class::Method<void(Ref*)>("ApplyPlayerFleetsData")),
                  RosterHook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(FleetPlayerData::Class::Method<bool(Ref*)>("UpdateShip")), ShipHook);
  IL2CPP_STAGE_AT(
      hooks,
      il2cpp::CheckedEntry(FleetPlayerData::Class::Method<bool(Ref*, AbilityService*, int64_t)>("UpdateStatusEffect")),
      StatusHook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(BuffEvents::Class::Method<void()>("FireEvents")), BuffsHook);
  IL2CPP_STAGE_AT(
      hooks, il2cpp::CheckedEntry(AbilityEvents::Class::Method<void(Ref*)>("AddToExpiredActivatedAbilityCooldowns")),
      CooldownEndHook);
  IL2CPP_STAGE_AT(hooks,
                  il2cpp::CheckedEntry(AbilityEvents::Class::Method<void(StatusEffect*)>("AddToRemovedStatusEffects")),
                  EffectEndHook);
  IL2CPP_STAGE_AT(hooks,
                  il2cpp::CheckedEntry(
                      game::StatusEvents::StaticMethod<void(StatusEffect*, Ref*)>("TriggerStatusEffectRemovedEvent")),
                  LegacyEndHook);
  IL2CPP_STAGE_AT(hooks,
                  il2cpp::CheckedEntry(FleetBarViewController::Class::Method<void(FleetPlayerData*)>(
                      "DidSelectPlayerFleetEventHandler")),
                  SelectionHook);
  IL2CPP_STAGE_AT(
      hooks,
      il2cpp::CheckedEntry(ShipActionPanelLocalViewController::Class::Method<void(Ref*, Ref*)>("BindDataContext")),
      PanelHook);
  return hooks.Commit();
}
} // namespace dock_timer_observer

dock_timer::ActiveCooldowns dock_timer::SelectedCooldowns(FleetPlayerData* fleet, int64_t ship)
{
  using namespace dock_timer_observer;
  // The selected HUD may run before this frame's service notifications
  // drain. In that case leave the panel on its own freshly queried data.
  if (!active || !active->options.cooldowns || active->resync || !active->sampledAt || !fleet
      || !Config::Get().ui.ship_dock_cooldowns || pending.Has(Start | Roster | Activation | Skills | CooldownEnd))
    return {};
  const auto dock = std::ranges::find_if(active->docks, [&](const Dock& d) { return d.owner.ship == ship; });
  const auto now  = active->Now();
  if (dock == active->docks.end() || !dock->cooldowns.valid
      || std::ranges::none_of(dock->cooldowns.entries, [=](const Entry& e) { return e.due > now; }))
    return {};
  const auto slot = fleet->TryCall<"get_Index", int32_t()>();
  const auto id   = fleet->TryId();
  if (!slot || !id)
    return {};
  return Snapshot(*dock, {slot.value, id.value, ship}, now);
}

const Feature kDockTimers{"DockTimers",
                          &Config::Patches::docktimerhooks,
                          dock_timer_observer::Install,
                          dock_timer_observer::Frame,
                          InstallRequirement::kOptional,
                          dock_timer_observer::Reset};
