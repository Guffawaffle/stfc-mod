// Fleet transitions, mining depletion and Wave Defense start alerts.
#include "config.h"
#include "features/features.h"
#include "features/fleet_arrival_tracker.h"
#include "features/fleet_audio_activation.h"
#include "features/fleet_notification_settings.h"
#include "features/fleet_notification_types.h"
#include "features/fleet_opc_sample.h"
#include "features/fleet_watch.h"
#include "features/miner_opc_tracker.h"
#include "features/notification_audio.h"
#include "features/notifications.h"
#include "frame.h"
#include "game/notifications.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <string>
#include <string_view>

namespace
{
constexpr int kAlertFleetSlotCount = 10;
void          RefreshFleetAlerts();

using TransitionPredicate = bool (*)(FleetState before, FleetState after);

struct TransitionRule {
  FleetNotificationKind kind;
  TransitionPredicate   matches;
  std::string_view      title;
  std::string_view      message;
};

constexpr bool state_is_destination(FleetState state)
{
  switch (state) {
    case FleetState::IdleInSpace:
    case FleetState::CanRecall:
    case FleetState::CanEngage:
    case FleetState::CanLocate:
    case FleetState::Deployed:
    case FleetState::Capturing:
      return true;
    default:
      return false;
  }
}

constexpr bool state_can_dock_from_space(FleetState state)
{
  switch (state) {
    case FleetState::IdleInSpace:
    case FleetState::Mining:
    case FleetState::Battling:
    case FleetState::WarpCharging:
    case FleetState::Warping:
    case FleetState::Impulsing:
    case FleetState::Capturing:
    case FleetState::CanRecall:
    case FleetState::CanEngage:
    case FleetState::CanLocate:
    case FleetState::Deployed:
      return true;
    default:
      return false;
  }
}

constexpr bool arrived_at_destination(FleetState before, FleetState after)
{ return before == FleetState::Impulsing && state_is_destination(after); }

constexpr bool started_mining(FleetState before, FleetState after)
{ return before != FleetState::Mining && after == FleetState::Mining; }

constexpr bool docked(FleetState before, FleetState after)
{ return before != FleetState::Repairing && after == FleetState::Docked && state_can_dock_from_space(before); }

constexpr bool repair_complete(FleetState before, FleetState after)
{ return before == FleetState::Repairing && after == FleetState::Docked; }

constexpr std::array kTransitionRules{
    TransitionRule{FleetNotificationKind::ArrivedAtDestination, arrived_at_destination, "Fleet Arrived",
                   "has reached its destination"},
    TransitionRule{FleetNotificationKind::StartedMining, started_mining, "Fleet Mining", "started mining"},
    TransitionRule{FleetNotificationKind::Docked, docked, "Fleet Docked", "docked"},
    TransitionRule{FleetNotificationKind::RepairComplete, repair_complete, "Repair Complete", "finished repairs"},
};

static_assert(arrived_at_destination(FleetState::Impulsing, FleetState::IdleInSpace));
static_assert(started_mining(FleetState::IdleInSpace, FleetState::Mining));
static_assert(docked(FleetState::Impulsing, FleetState::Docked));
static_assert(!docked(FleetState::Repairing, FleetState::Docked));
static_assert(repair_complete(FleetState::Repairing, FleetState::Docked));

FleetNotificationMask s_enabled_notifications = 0;
FleetNotificationMask s_enabled_events        = 0;
FleetNotificationMask s_available_events      = 0;
FleetAudioActivation  s_audio_activation;

const NotificationAudioCue& FleetCue(FleetNotificationKind kind)
{
  const auto& audio = Config::Get().audio;
  switch (kind) {
    case FleetNotificationKind::ArrivedInSystem:
      return audio.alert_fleet_arrived_in_system;
    case FleetNotificationKind::ArrivedAtDestination:
      return audio.alert_fleet_arrived_at_destination;
    case FleetNotificationKind::StartedMining:
      return audio.alert_fleet_started_mining;
    case FleetNotificationKind::NodeDepleted:
      return audio.alert_fleet_node_depleted;
    case FleetNotificationKind::Docked:
      return audio.alert_fleet_docked;
    case FleetNotificationKind::RepairComplete:
      return audio.alert_fleet_repair_complete;
    case FleetNotificationKind::MinerOpc:
      return audio.alert_fleet_miner_opc;
    default: {
      static const NotificationAudioCue silent;
      return silent;
    }
  }
}

bool notification_enabled(FleetNotificationKind kind)
{ return (s_enabled_notifications & fleet_notification_bit(kind)) != 0; }

bool event_enabled(FleetNotificationKind kind)
{ return (s_enabled_events & fleet_notification_bit(kind)) != 0; }

void play_event_audio(FleetNotificationKind kind, int slot = -1)
{
  if (!s_audio_activation.Allows(slot, kind))
    return;
  PlayNotificationSound(FleetCue(kind));
}

std::string normalize_name(std::string name)
{
  constexpr std::string_view live_suffix = "_LIVE";
  if (name.ends_with(live_suffix)) {
    name.erase(name.size() - live_suffix.size());
  }
  for (auto& character : name) {
    if (character == '_') {
      character = ' ';
    }
  }
  return name;
}

std::string fleet_subject(FleetPlayerData* fleet)
{
  auto* hull = fleet ? fleet->Hull() : nullptr;
  return hull && hull->name() ? normalize_name(il2cpp::ToUtf8(hull->name())) : "fleet";
}

std::array<MinerOpcTracker, kAlertFleetSlotCount> s_miner_opc{};

void observe_miner_opc(const fleet_watch::Snapshot& snapshot, FleetPlayerData* fleet, bool publish)
{
  s_audio_activation.Observe(snapshot.slot);
  if (!event_enabled(FleetNotificationKind::MinerOpc) || snapshot.slot < 0 || snapshot.slot >= kAlertFleetSlotCount) {
    return;
  }
  const bool mining = snapshot.state == FleetState::Mining;
  const auto cargo  = mining ? fleet_opc::Read(fleet, snapshot.slot, static_cast<int64_t>(snapshot.fleet_id),
                                               static_cast<int32_t>(snapshot.state))
                             : fleet_opc::Cargo{};
  if (!s_miner_opc[snapshot.slot].Observe(snapshot.fleet_id, mining, cargo.known, cargo.opc, publish)) {
    return;
  }
  spdlog::debug("[FleetNotifications] event=MinerOPC slot={} fleet={}", snapshot.slot, snapshot.fleet_id);
  play_event_audio(FleetNotificationKind::MinerOpc, snapshot.slot);
  if (notification_enabled(FleetNotificationKind::MinerOpc)) {
    EmitDesktopNotification("Miner Is OPC", "Your " + fleet_subject(fleet) + " is now over protected cargo.");
  }
}

FleetArrivalPhase arrival_phase(FleetState state)
{
  switch (state) {
    case FleetState::WarpCharging:
      return FleetArrivalPhase::Charging;
    case FleetState::Warping:
      return FleetArrivalPhase::Warping;
    case FleetState::Impulsing:
      return FleetArrivalPhase::Impulsing;
    default:
      return FleetArrivalPhase::Other;
  }
}

std::array<FleetArrivalTracker, kAlertFleetSlotCount> s_arrivals{};

void emit_transition(const fleet_watch::Transition& transition)
{
  const auto slot = transition.after.slot;
  if (event_enabled(FleetNotificationKind::ArrivedInSystem) && slot >= 0 && slot < kAlertFleetSlotCount) {
    const bool native_warp = transition.after.state == FleetState::Impulsing && transition.fleet
                             && transition.fleet->Get<"PreviousState", FleetState>() == FleetState::Warping;
    if (s_arrivals[slot].Observe(transition.after.fleet_id, transition.observation_epoch,
                                 arrival_phase(transition.before.state), arrival_phase(transition.after.state),
                                 native_warp)) {
      play_event_audio(FleetNotificationKind::ArrivedInSystem, slot);
      if (notification_enabled(FleetNotificationKind::ArrivedInSystem))
        EmitDesktopNotification("Fleet Arrived", "Your " + fleet_subject(transition.fleet) + " has arrived in-system");
    }
  }
  for (const auto& rule : kTransitionRules) {
    if (!event_enabled(rule.kind) || !rule.matches(transition.before.state, transition.after.state)) {
      continue;
    }
#ifdef _MODDBG
    spdlog::info("[FleetNotificationsProbe] event={} fleet={} oldState={} newState={}",
                 fleet_notification_name(rule.kind), transition.after.fleet_id,
                 static_cast<int>(transition.before.state), static_cast<int>(transition.after.state));
#endif
    play_event_audio(rule.kind, slot);
    if (notification_enabled(rule.kind)) {
      EmitDesktopNotification(rule.title, "Your " + fleet_subject(transition.fleet) + " " + std::string{rule.message});
    }
  }
}

constexpr bool needs_fast_poll(FleetNotificationMask enabled, FleetState state)
{
  constexpr auto arrival_events       = fleet_notification_bit(FleetNotificationKind::ArrivedInSystem)
                                        | fleet_notification_bit(FleetNotificationKind::ArrivedAtDestination);
  constexpr auto post_warp_events     = arrival_events | fleet_notification_bit(FleetNotificationKind::StartedMining)
                                        | fleet_notification_bit(FleetNotificationKind::Docked);
  constexpr auto post_impulse_events  = fleet_notification_bit(FleetNotificationKind::ArrivedAtDestination)
                                        | fleet_notification_bit(FleetNotificationKind::StartedMining)
                                        | fleet_notification_bit(FleetNotificationKind::Docked);
  constexpr auto post_activity_events = fleet_notification_bit(FleetNotificationKind::StartedMining)
                                        | fleet_notification_bit(FleetNotificationKind::Docked);

  switch (state) {
    case FleetState::WarpCharging:
    case FleetState::Warping:
      return (enabled & post_warp_events) != 0;
    case FleetState::Impulsing:
      return (enabled & post_impulse_events) != 0;
    case FleetState::Battling:
    case FleetState::Capturing:
      return (enabled & post_activity_events) != 0;
    case FleetState::Repairing:
      return (enabled & fleet_notification_bit(FleetNotificationKind::RepairComplete)) != 0;
    default:
      return false;
  }
}

bool needs_enabled_fast_poll(FleetState state)
{ return needs_fast_poll(s_enabled_events, state); }

static_assert(needs_fast_poll(fleet_notification_bit(FleetNotificationKind::ArrivedInSystem), FleetState::Warping));
static_assert(!needs_fast_poll(fleet_notification_bit(FleetNotificationKind::ArrivedInSystem), FleetState::Impulsing));
static_assert(needs_fast_poll(fleet_notification_bit(FleetNotificationKind::StartedMining), FleetState::Battling));
static_assert(needs_fast_poll(fleet_notification_bit(FleetNotificationKind::RepairComplete), FleetState::Repairing));
static_assert(!needs_fast_poll(0, FleetState::Warping));
// Audio-only subscriptions use the same event mask and fast-poll path as desktop alerts.
static_assert(needs_fast_poll(0 | fleet_notification_bit(FleetNotificationKind::ArrivedInSystem), FleetState::Warping));
static_assert(!needs_fast_poll(fleet_notification_bit(FleetNotificationKind::NodeDepleted), FleetState::Mining));

system_alerts::Depletions depletions;
system_alerts::WaveStarts wave_starts;
bool                      wave_start_ready = false;

// The local challenge subscribes to StatusUpdated after joining. Only a transition
// to OnGoing raises this event. Never infer a start from a view or a join action.
void WaveStartedHook(auto original, system_alerts::WaveManager* self)
{
  original(self);
  if (ModSessionSuspended() || !self)
    return;
  const auto& config  = Config::Get();
  const auto  desktop = config.ui.notify_wave_defense_start;
  const auto  cue     = config.audio.alert_wave_defense_start;
  if ((!desktop && !cue.enabled()) || !self->Started(wave_starts))
    return;
  if (cue.enabled())
    PlayNotificationSound(cue);
  if (desktop)
    EmitDesktopNotification("Wave Defense", "Your Wave Defense has started.");
}

bool InstallWaveStart()
{
  il2cpp::HookSet hooks("WaveDefenseStart");
  IL2CPP_STAGE_AT(
      hooks,
      il2cpp::CheckedEntry(system_alerts::WaveManager::Class::Method<void()>("OnWaveDefenseStartedEventHandler")),
      WaveStartedHook);
  wave_start_ready = hooks.Commit();
  return wave_start_ready;
}

FleetPlayerData* find_fleet(uint64_t fleet_id)
{
  auto* manager = FleetsManager::Existing();
  if (!manager || !manager->HasFleetService()) {
    return nullptr;
  }
  for (int slot = 0; slot < kAlertFleetSlotCount; ++slot) {
    auto* fleet = manager->GetFleetPlayerData(slot);
    if (fleet && fleet->Id() == static_cast<int64_t>(fleet_id)) {
      return fleet;
    }
  }
  return nullptr;
}

void ToastFleetObserver_HandleMiningDepleted_Hook(auto original, ToastFleetObserver* self, int64_t fleet_id)
{
  // Polling/frame registration can be unavailable independently of this native observer.
  RefreshFleetAlerts();
  if (notification_enabled(FleetNotificationKind::NodeDepleted)) {
    ScopedToastNotificationSuppression suppress_duplicate_forwarding;
    original(self, fleet_id);
  } else {
    original(self, fleet_id);
  }
  if (!event_enabled(FleetNotificationKind::NodeDepleted))
    return;
  if (fleet_id <= 0)
    return;
  auto       fleet_root = il2cpp::GcHandle::Strong(find_fleet(static_cast<uint64_t>(fleet_id)));
  auto*      fleet      = fleet_root.Get<FleetPlayerData>();
  const auto visit      = system_alerts::MiningVisit(fleet, fleet_id);
  const bool deliver    = depletions.Accept(fleet_id, visit, system_alerts::Depletions::Clock::now());
#ifdef _MODDBG
  spdlog::info("[FleetNodeDepletion] known_visit={} deliver={} desktop={}", visit.has_value(), deliver,
               notification_enabled(FleetNotificationKind::NodeDepleted));
#endif
  if (!deliver)
    return;
  play_event_audio(FleetNotificationKind::NodeDepleted);
  if (notification_enabled(FleetNotificationKind::NodeDepleted)) {
    EmitDesktopNotification("Node Depleted", fleet ? "Your " + fleet_subject(fleet) + " depleted its node."
                                                   : "A mining fleet depleted its node.");
  }
}

bool InstallNodeDepletion()
{
  il2cpp::HookSet hooks("FleetNodeDepletion");
  IL2CPP_STAGE(hooks, ToastFleetObserver::Class::Method<void(int64_t)>("HandleMiningDepleted"),
               ToastFleetObserver_HandleMiningDepleted_Hook);
  if (!hooks.Commit())
    return false;
  s_available_events |= fleet_notification_bit(FleetNotificationKind::NodeDepleted);
  RefreshFleetAlerts();
  return true;
}

void RefreshFleetAlerts()
{
  FleetNotificationMask audio = 0;
  for (const auto& entry : kFleetNotificationCatalog)
    if (FleetCue(entry.kind).enabled())
      audio |= fleet_notification_bit(entry.kind);
  const auto previous     = s_enabled_events;
  s_enabled_notifications = Config::Get().ui.notify_fleet_events & s_available_events;
  if (s_enabled_notifications)
    InitializeDesktopNotifications();
  static FleetNotificationMask previous_audio = 0;
  s_audio_activation.Enable(audio & ~previous_audio);
  previous_audio            = audio;
  s_enabled_events          = (s_enabled_notifications | audio) & s_available_events;
  const auto newly_observed = s_enabled_events & ~previous;
  if (newly_observed & fleet_notification_bit(FleetNotificationKind::ArrivedInSystem))
    s_arrivals = {};
  if (newly_observed & fleet_notification_bit(FleetNotificationKind::MinerOpc))
    s_miner_opc = {};
}

bool InstallFleetNotifications()
{
  if (!fleet_watch::Subscribe(
          {emit_transition, needs_enabled_fast_poll, observe_miner_opc,
           [] { return (s_enabled_events & ~fleet_notification_bit(FleetNotificationKind::NodeDepleted)) != 0; }}))
    return false;
  s_available_events |= kAllFleetNotifications & ~fleet_notification_bit(FleetNotificationKind::NodeDepleted);
  RefreshFleetAlerts();
  return true;
}
} // namespace

bool FleetNotificationAudioAvailable(FleetNotificationKind kind)
{ return (s_available_events & fleet_notification_bit(kind)) != 0; }
void RefreshFleetNotificationAudio()
{ RefreshFleetAlerts(); }

const Feature kFleetNotifications{"FleetNotifications", &Config::Patches::fleetnotificationhooks,
                                  InstallFleetNotifications, RefreshFleetAlerts};
const Feature kFleetNodeDepletion{"FleetNodeDepletion", &Config::Patches::fleetnotificationhooks, InstallNodeDepletion};

bool WaveStartAvailable()
{ return wave_start_ready; }

const Feature kWaveDefenseStart{"WaveDefenseStart", &Config::Patches::fleetnotificationhooks, InstallWaveStart};
