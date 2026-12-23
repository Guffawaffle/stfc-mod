// [control] kirshara_fixes: three fixes for the Kir'Shara action queue, each with its own [patches] group.
//
// - ActionQueueRecovery hands a failed course response straight to the native planner when its target is gone.
// - ThinQueueProtection resumes a fleet the native planner or watchdog left idle after pruning its queue.
// - QueueAddressGuard keeps a queue from being cleared over a misreported fleet address.
//
// The decisions live in action_queue.h. The hooks here gather evidence around the game's own handlers, and only
// ever call back into the game's own entry points; they never edit queues, flags or retry counts.

#include "features/action_queue.h"
#include "config.h"
#include "features/features.h"
#include "hook_activity.h"

#include "game/queues.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <mutex>
#include <ranges>
#include <utility>
#include <vector>

namespace
{
using Clock = action_queue::Clock;

// The only check a hook needs: each fix installs whole or not at all, so a hook that runs has its partners.
bool QueueFixesEnabled()
{
  const auto& control = Config::Get().control;
  return control.kirshara_fixes && control.queue_enabled;
}

// Sets a thread-local for the length of one native call, so hooks the game reaches from inside it can see it.
template <typename T> class QueueCallScope
{
public:
  QueueCallScope(T& slot, T value)
      : slot_(slot)
      , previous_(std::exchange(slot, value))
  {
  }
  ~QueueCallScope()
  { slot_ = previous_; }
  QueueCallScope(const QueueCallScope&)            = delete;
  QueueCallScope& operator=(const QueueCallScope&) = delete;

private:
  T& slot_;
  T  previous_;
};

ActionQueueInstance* FindQueue(ActionQueueManager* manager, int64_t fleet_id)
{
  for (auto* queue : il2cpp::Items(manager->battleQueue()))
    if (queue && queue->PlayerFleetId() == fleet_id)
      return queue;
  return nullptr;
}

// Empty, which reads as no queue, when the queue or any captured action cannot be read.
action_queue::QueueSnapshot SnapshotOf(ActionQueueInstance* queue)
{
  auto* actions = queue && ActionQueueInstance::SafetyFieldsAvailable() ? queue->actionQueue() : nullptr;
  if (!actions)
    return {};
  const auto count = actions->TryCall<"get_Count", int32_t>();
  if (!count || count.value < 0)
    return {};
  action_queue::QueueSnapshot snapshot{
      .player_fleet_id        = queue->PlayerFleetId(),
      .count                  = count.value,
      .is_engaging            = queue->IsEngaging(),
      .last_engaged_target_id = queue->LastEngagedTargetId(),
      .pending_target_id      = queue->PendingEngageTargetId(),
  };
  const auto captured = std::min(snapshot.count, static_cast<int>(snapshot.target_ids.size()));
  for (int i = 0; i < captured; ++i) {
    const auto action = actions->TryCall<"get_Item", QueueableAction*(int32_t)>(i);
    const auto target = action && action.value && action.value->Is<QueueableAction>() ? action.value->FleetId() : 0;
    if (!target)
      return {};
    snapshot.target_ids[snapshot.captured_target_count++] = target;
  }
  snapshot.targets_truncated = snapshot.count > snapshot.captured_target_count;
  snapshot.head_target_id    = snapshot.count ? snapshot.target_ids[0] : 0;
  snapshot.present           = snapshot.player_fleet_id != 0;
  return snapshot;
}

// --- Faster queue recovery ---

// Shared by four hooks; locked rather than assuming they all run on the game thread.
std::mutex recovery_mutex;
// Never destroyed: freeing a GC handle in a static destructor can run after the runtime has shut down.
auto& recovery_requests = *new action_queue::Requests<il2cpp::GcHandle>;

// What the course response handler knew on entry, for the retry decision it makes inside.
struct CourseContext {
  int64_t              fleet_id{}, target_id{};
  ActionQueueInstance* queue{};
  bool                 engaging_at_entry{};
};
thread_local CourseContext* current_course = nullptr;

void ClearRequests()
{
  std::lock_guard lock(recovery_mutex);
  recovery_requests.Clear();
}

// `target`, when given, is checked against every queued action; otherwise only the head is read.
action_queue::RetryState RetryStateOf(ActionQueueInstance* queue, int64_t target = 0)
{
  if (!queue || !ActionQueueInstance::SafetyFieldsAvailable())
    return {};
  action_queue::RetryState state{
      .fleet    = queue->PlayerFleetId(),
      .attempt  = queue->LastEngageAttemptTime(),
      .engaging = queue->IsEngaging(),
  };
  auto* actions = queue->actionQueue();
  if (!actions)
    return state;
  const auto count = actions->TryCall<"get_Count", int32_t>();
  if (!count || count.value < 0)
    return state;
  state.count = count.value;
  if (state.count > 0) {
    const auto head = actions->TryCall<"get_Item", QueueableAction*(int32_t)>(0);
    if (!head || !head.value || !head.value->Is<QueueableAction>())
      return state;
    state.front = head.value->FleetId();
    if (!state.front)
      return state;
  }
  if (target) {
    // Iterate the one qualified count. List::end() performs a second unchecked Count call, whose failure reads
    // as zero and could otherwise establish false absence from a nonempty secondary fleet queue.
    for (int i = 0; i < state.count; ++i) {
      const auto action = actions->TryCall<"get_Item", QueueableAction*(int32_t)>(i);
      if (!action || !action.value || !action.value->Is<QueueableAction>() || !action.value->FleetId())
        return state;
      state.contains_target |= action.value->FleetId() == target;
    }
  }
  state.valid = state.fleet != 0;
  return state;
}

// An unreadable queue might hold the target, so it counts as holding it.
bool AbsentFromAllQueues(ActionQueueManager* manager, int64_t target)
{
  auto* queues = manager->battleQueue();
  return queues && std::ranges::all_of(*queues, [target](ActionQueueInstance* queue) {
           if (!queue)
             return true;
           const auto state = RetryStateOf(queue, target);
           return state.valid && !state.contains_target;
         });
}

EngageResult ActionQueueManager_TryPlanPathAndEngageTarget_Hook(auto original, ActionQueueManager* _this,
                                                                FleetPlayerData* fleet, ActionQueueInstance* queue)
{
  uint64_t serial = 0;
  if (QueueFixesEnabled()) {
    const auto      state = RetryStateOf(queue);
    std::lock_guard lock(recovery_mutex);
    serial = recovery_requests.Remember(queue, state, Clock::now());
  } else {
    ClearRequests();
  }
  const auto result = original(_this, fleet, queue);
  // Only a dispatched attempt can be answered by a course response.
  if (serial && result != EngageResult::Success) {
    std::lock_guard lock(recovery_mutex);
    recovery_requests.Cancel(serial);
  }
  return result;
}

// Called by the game from inside OnSetCourseResponseEventHandler.
bool ActionQueueManager_ShouldRetryFailedSetCourse_Hook(auto original, ActionQueueManager* _this, int64_t target,
                                                        ActionQueueInstance* queue)
{
  if (!QueueFixesEnabled())
    ClearRequests();
  const bool retry = original(_this, target, queue);
  if (retry || !QueueFixesEnabled() || !current_course)
    return retry;
  const auto& course = *current_course;
  const auto  state  = RetryStateOf(queue, target);
  // Absence from every queue is checked below, last, because it reads all of them.
  if (course.target_id != target
      || !action_queue::CanAdvance(state, course.fleet_id, target, course.engaging_at_entry, course.queue == queue,
                                   true))
    return retry;
  // The native false branch removes the target from every fleet's queue. Leave that to it while any queue might
  // still hold the target.
  if (!AbsentFromAllQueues(_this, target) || !QueueFixesEnabled())
    return retry;
  std::lock_guard lock(recovery_mutex);
  if (!recovery_requests.Consume(queue, state, target, Clock::now()))
    return retry;
  // True takes the handler's retry branch, which runs the native planner for this fleet with all of its checks.
  return true;
}

void ActionQueueManager_OnSetCourseResponseEventHandler_Hook(auto original, ActionQueueManager* _this,
                                                             SetCourseResponse response)
{
  const bool enabled = QueueFixesEnabled();
  if (!enabled)
    ClearRequests();
  CourseContext course{response.fleet_id};
  if (enabled && !response.success && !response.is_recall && il2cpp::Unbox(response.target_id, course.target_id)) {
    course.queue             = FindQueue(_this, response.fleet_id);
    course.engaging_at_entry = course.queue && course.queue->IsEngaging();
  }
  QueueCallScope scope(current_course, &course);
  original(_this, response);
}

// Session end, invalidation and quit all pass through here, while the runtime can still free the weak handles.
void ActionQueueManager_StopWatchdogAndClearAllQueues_Hook(auto original, ActionQueueManager* _this)
{
  ClearRequests();
  original(_this);
}

// --- Thin queue protection ---

ActionQueueInstance* FindQueueWithHead(ActionQueueManager* manager, int64_t target)
{
  for (auto* queue : il2cpp::Items(manager->battleQueue()))
    if (const auto snapshot = SnapshotOf(queue); snapshot.present && snapshot.head_target_id == target)
      return queue;
  return nullptr;
}

// Asks the fleet to engage its new head after a native call pruned its queue, when the evidence allows it.
bool ResumeAfterPrune(ActionQueueManager* manager, ActionQueueInstance* queue, FleetPlayerData* fleet, bool idle,
                      const action_queue::QueueSnapshot& before, const action_queue::QueueSnapshot& after,
                      const char* source)
{
  if (!action_queue::IsNativePruneResumeCandidate(QueueFixesEnabled(), idle, before, after))
    return false;
  const auto confirmed = SnapshotOf(queue);
  if (!action_queue::IsStableResumePostcondition(after, confirmed) || !QueueFixesEnabled())
    return false;
  // A contained native exception is unavailable evidence, never EngageResult::Success (whose value is zero).
  const auto result =
      manager->TryCall<"TryPlanPathAndEngageTarget", EngageResult(FleetPlayerData*, ActionQueueInstance*)>(fleet,
                                                                                                           queue);
  if (!result)
    return false;
  spdlog::info("[ThinQueueProtection] resumed fleet {} after the {} pruned it: head {} -> {} of {}, {}",
               confirmed.player_fleet_id, source, before.head_target_id, confirmed.head_target_id, confirmed.count,
               action_queue::EngageResultName(static_cast<int>(result.value)));
  return result.value == EngageResult::Success;
}

bool ActionQueueManager_DoPlanPathAndEngageTarget_Hook(auto original, ActionQueueManager* _this, FleetPlayerData* fleet)
{
  if (!QueueFixesEnabled() || !fleet)
    return original(_this, fleet);
  const auto id     = fleet->Id();
  auto*      queue  = FindQueue(_this, id);
  const auto before = SnapshotOf(queue);
  const bool result = original(_this, fleet);
  // A replaced queue (a new session) is not evidence of pruning.
  if (FindQueue(_this, id) != queue)
    return result;
  const auto after = SnapshotOf(queue);
  const auto state = fleet->TryCall<"get_CurrentState", FleetState>();
  const bool idle  = !result && before.player_fleet_id == id && state && state.value == FleetState::IdleInSpace;
  return ResumeAfterPrune(_this, queue, fleet, idle, before, after, "planner") || result;
}

void ActionQueueManager_HandleStall_Hook(auto original, ActionQueueManager* _this, ActionQueueInstance* queue,
                                         FleetPlayerData* fleet, FleetDeployedData* deployed)
{
  if (!QueueFixesEnabled() || !fleet || !deployed)
    return original(_this, queue, fleet, deployed);
  const auto before = SnapshotOf(queue);
  original(_this, queue, fleet, deployed);
  if (FindQueue(_this, before.player_fleet_id) != queue)
    return;
  const auto after          = SnapshotOf(queue);
  const auto player_state   = fleet->TryCall<"get_CurrentState", FleetState>();
  const auto deployed_state = deployed->TryCall<"get_CurrentState", DeployedFleetState>();
  const auto destroyed      = deployed->TryCall<"get_IsDestroyed", bool>();
  const auto battling       = deployed->TryCall<"get_CurrentlyBattling", bool>();
  const bool idle = before.player_fleet_id == fleet->Id() && before.player_fleet_id == deployed->Id() && player_state
                    && player_state.value == FleetState::IdleInSpace && deployed_state
                    && deployed_state.value == DeployedFleetState::Idle && destroyed && !destroyed.value && battling
                    && !battling.value;
  ResumeAfterPrune(_this, queue, fleet, idle, before, after, "watchdog");
}

// A destroyed target can stay at the head of an idle queue after disposal; the game's ProcessQueue removes it.
void ActionQueueManager_OnFleetsDisposedEventHandler_Hook(auto original, ActionQueueManager* _this,
                                                          il2cpp::List<FleetDeployedData*>* fleets)
{
  if (!QueueFixesEnabled())
    return original(_this, fleets);
  // Read before the game disposes of them.
  std::vector<int64_t> destroyed;
  for (auto* fleet : il2cpp::Items(fleets))
    if (fleet && fleet->IsDestroyed() && fleet->RemovalReason() == FleetRemovalReason::Destroyed)
      if (const auto id = fleet->Id(); id && !std::ranges::contains(destroyed, id))
        destroyed.push_back(id);
  original(_this, fleets);
  for (const auto target : destroyed) {
    if (!QueueFixesEnabled())
      break;
    auto*      source = FindQueueWithHead(_this, target);
    const auto before = SnapshotOf(source);
    if (!action_queue::ShouldProcessDestroyedHead(true, true, target, before)
        || FindQueueWithHead(_this, target) != source)
      continue;
    const auto confirmed = SnapshotOf(source);
    if (!QueueFixesEnabled() || !action_queue::ShouldProcessDestroyedHead(true, true, target, confirmed)
        || confirmed.player_fleet_id != before.player_fleet_id || confirmed.count != before.count)
      continue;
    if (_this->TryCall<"ProcessQueue", void(int64_t, bool)>(target, false))
      spdlog::info("[ThinQueueProtection] processed destroyed target {} at the head of fleet {}'s queue", target,
                   confirmed.player_fleet_id);
  }
}

// --- Queue address guard ---

// Set while the game handles a player-state event, the only time a queue is cleared over a misreported address.
thread_local bool in_player_state_event = false;

// What the queue's address check has seen so far: the fleet's own deployment, and the target being compared.
struct AddressCheck {
  FleetPlayerData*   fleet{};
  int64_t            fleet_id{};
  bool               own_resolved{};
  FleetDeployedData* own_deployment{};
  FleetDeployedData* target{};
};
// Borrowed only during the native comparison. Recheck live policy after managed calls before substituting.
thread_local AddressCheck* current_address_check = nullptr;

action_queue::Address AddressOf(NodeAddress* address)
{
  if (!address)
    return {};
  const auto galaxy   = address->TryCall<"get_Galaxy", int64_t>();
  const auto system   = address->TryCall<"get_System", int64_t>();
  const auto planet   = address->TryCall<"get_Planet", int64_t>();
  const auto instance = address->TryCall<"get_Instance", int32_t>();
  if (!galaxy || !system || !planet || !instance)
    return {};
  action_queue::Address value{true, galaxy.value, system.value, planet.value, instance.value};
  value.valid = value.galaxy >= 0 && value.system > 0 && value.planet >= 0 && value.instance >= 0;
  return value;
}

// The fleet's own slot holds its queue, and every queued action names a target.
bool OwnsNonemptyQueue(ActionQueueManager* manager, FleetPlayerData* fleet, int64_t fleet_id)
{
  const auto index = fleet->TryCall<"get_Index", int32_t>();
  if (!index)
    return false;
  auto* queue   = il2cpp::At(manager->battleQueue(), index.value);
  auto* actions = fleet_id && queue && queue->PlayerFleetId() == fleet_id ? queue->actionQueue() : nullptr;
  if (!actions)
    return false;
  const auto count = actions->TryCall<"get_Count", int32_t>();
  if (!count || count.value <= 0)
    return false;
  for (int32_t i = 0; i < count.value; ++i) {
    const auto action = actions->TryCall<"get_Item", QueueableAction*(int32_t)>(i);
    if (!action || !action.value || !action.value->Is<QueueableAction>() || !action.value->FleetId())
      return false;
  }
  return true;
}

bool IsOwnDeployment(FleetDeployedData* deployment, int64_t fleet_id)
{
  auto* model = deployment->deploymentFleet();
  return deployment->localPlayerFleet() && model && model->FleetId() == fleet_id;
}

void ActionQueueManager_OnPlayerFleetStateChangedEventHandler_Hook(auto original, ActionQueueManager* _this,
                                                                   il2cpp::List<FleetPlayerData*>* fleets)
{
  hook_activity::monitor.Hit(hook_activity::Id::Queue);
  if (!QueueFixesEnabled())
    return original(_this, fleets);
  QueueCallScope scope(in_player_state_event, true);
  original(_this, fleets);
}

bool ActionQueueManager_DoesFleetQueueContainMismatchedAddressTargets_Hook(auto original, ActionQueueManager* _this,
                                                                           FleetPlayerData* fleet)
{
  if (!QueueFixesEnabled() || !in_player_state_event || !fleet)
    return original(_this, fleet);
  const auto fleet_id = fleet->Id();
  if (!OwnsNonemptyQueue(_this, fleet, fleet_id))
    return original(_this, fleet);
  AddressCheck   check{fleet, fleet_id};
  QueueCallScope scope(current_address_check, &check);
  return original(_this, fleet);
}

// The check reads the fleet's address once per target. Inside it, and only there, a fleet whose evidence matches
// the observed fault reports its own deployment's address. Nothing is written or remembered.
NodeAddress* FleetPlayerData_get_Address_Hook(auto original, FleetPlayerData* _this)
{
  auto* reported = original(_this);
  auto* check    = current_address_check;
  if (!check || !QueueFixesEnabled() || _this != check->fleet || !check->own_deployment || !check->target)
    return reported;
  auto*      own            = check->own_deployment;
  auto*      deployed       = own->address();
  const auto recall         = own->TryCall<"get_IsPlanningRecallCourse", bool>();
  const auto player_state   = _this->TryCall<"get_CurrentState", FleetState>();
  const auto deployed_state = own->TryCall<"get_CurrentState", DeployedFleetState>();
  const auto removal        = own->TryCall<"get_RemovalReason", FleetRemovalReason>();
  if (!recall || !player_state || !deployed_state || !removal)
    return reported;
  const action_queue::AddressEvidence evidence{
      .enabled            = true,
      .player_state_event = in_player_state_event,
      .owned_queue        = true,
      .owned_deployment   = IsOwnDeployment(own, check->fleet_id),
      .planning_recall    = recall.value,
      .player_state       = static_cast<int>(player_state.value),
      .deployed_state     = static_cast<int>(deployed_state.value),
      .removal_reason     = static_cast<int>(removal.value),
      .reported           = AddressOf(reported),
      .deployed           = AddressOf(deployed),
      .target             = AddressOf(check->target->address()),
  };
  if (!QueueFixesEnabled() || !action_queue::UseDeployedAddress(evidence))
    return reported;
  spdlog::debug("[QueueAddressGuard] fleet {} kept its queue: reported in system {}, deployed in system {}",
                check->fleet_id, evidence.reported.system, evidence.deployed.system);
  return deployed;
}

// The check looks up each queued target here. The fleet's own deployment is looked up once, alongside.
FleetDeployedData* DeploymentService_GetDeployedFleet_Hook(auto original, DeploymentService* _this, int64_t fleet_id)
{
  auto* result = original(_this, fleet_id);
  if (auto* check = current_address_check; check && QueueFixesEnabled()) {
    check->target = result;
    if (!std::exchange(check->own_resolved, true))
      check->own_deployment = original(_this, check->fleet_id);
  }
  return result;
}

// --- Installation ---

bool QueueTargetsDistinct(std::span<void* const> entries)
{
  for (size_t i = 0; i < entries.size(); ++i)
    if (entries[i] && std::ranges::contains(entries.first(i), entries[i]))
      return false;
  return true;
}

bool InstallActionQueueRecovery()
{
  if (!ActionQueueInstance::SafetyFieldsAvailable())
    return false;
  using Manager = ActionQueueManager::Class;
  const auto engage =
      Manager::Method<EngageResult(FleetPlayerData*, ActionQueueInstance*)>("TryPlanPathAndEngageTarget");
  const auto retry    = Manager::Method<bool(int64_t, ActionQueueInstance*)>("ShouldRetryFailedSetCourse");
  const auto response = Manager::Method<void(SetCourseResponse)>("OnSetCourseResponseEventHandler");
  const auto clear    = Manager::Method<void()>("StopWatchdogAndClearAllQueues");
  if (!queue_binding::ResponseLayout(response) || !queue_binding::EngageResultLayout(engage)) {
    spdlog::warn(
        "[ActionQueueRecovery] course response or engage result layout unavailable; leaving native handling unchanged");
    return false;
  }
  const std::array entries{il2cpp::CheckedEntry(engage), il2cpp::CheckedEntry(retry), il2cpp::CheckedEntry(response),
                           il2cpp::CheckedEntry(clear)};
  if (!QueueTargetsDistinct(entries)) {
    spdlog::warn(
        "[ActionQueueRecovery] incompatible callbacks share a native entry; leaving native handling unchanged");
    return false;
  }
  il2cpp::HookSet hooks("ActionQueueRecovery");
  IL2CPP_STAGE_AT(hooks, entries[0], ActionQueueManager_TryPlanPathAndEngageTarget_Hook);
  IL2CPP_STAGE_AT(hooks, entries[1], ActionQueueManager_ShouldRetryFailedSetCourse_Hook);
  IL2CPP_STAGE_AT(hooks, entries[2], ActionQueueManager_OnSetCourseResponseEventHandler_Hook);
  IL2CPP_STAGE_AT(hooks, entries[3], ActionQueueManager_StopWatchdogAndClearAllQueues_Hook);
  return hooks.Commit();
}

bool InstallThinQueueProtection()
{
  if (!ActionQueueInstance::SafetyFieldsAvailable())
    return false;
  using Manager = ActionQueueManager::Class;
  // Called rather than hooked: a missing one would read as a successful engage.
  if (!queue_binding::EngageResultLayout(
          Manager::Method<EngageResult(FleetPlayerData*, ActionQueueInstance*)>("TryPlanPathAndEngageTarget")))
    return false;
  const std::array entries{
      il2cpp::CheckedEntry(Manager::Method<bool(FleetPlayerData*)>("DoPlanPathAndEngageTarget")),
      il2cpp::CheckedEntry(
          Manager::Method<void(ActionQueueInstance*, FleetPlayerData*, FleetDeployedData*)>("HandleStall")),
      il2cpp::CheckedEntry(Manager::Method<void(il2cpp::List<FleetDeployedData*>*)>("OnFleetsDisposedEventHandler"))};
  if (!QueueTargetsDistinct(entries)) {
    spdlog::warn(
        "[ThinQueueProtection] incompatible callbacks share a native entry; leaving native handling unchanged");
    return false;
  }
  il2cpp::HookSet hooks("ThinQueueProtection");
  IL2CPP_STAGE_AT(hooks, entries[0], ActionQueueManager_DoPlanPathAndEngageTarget_Hook);
  IL2CPP_STAGE_AT(hooks, entries[1], ActionQueueManager_HandleStall_Hook);
  IL2CPP_STAGE_AT(hooks, entries[2], ActionQueueManager_OnFleetsDisposedEventHandler_Hook);
  return hooks.Commit();
}

bool InstallQueueAddressGuard()
{
  using Manager = ActionQueueManager::Class;
  il2cpp::HookSet hooks("QueueAddressGuard");
  IL2CPP_STAGE(hooks, Manager::Method<void(il2cpp::List<FleetPlayerData*>*)>("OnPlayerFleetStateChangedEventHandler"),
               ActionQueueManager_OnPlayerFleetStateChangedEventHandler_Hook);
  IL2CPP_STAGE(hooks, Manager::Method<bool(FleetPlayerData*)>("DoesFleetQueueContainMismatchedAddressTargets"),
               ActionQueueManager_DoesFleetQueueContainMismatchedAddressTargets_Hook);
  IL2CPP_STAGE(hooks, FleetPlayerData::Class::Method<NodeAddress*()>("get_Address"), FleetPlayerData_get_Address_Hook);
  IL2CPP_STAGE(hooks, DeploymentService::Class::Method<FleetDeployedData*(int64_t)>("GetDeployedFleet"),
               DeploymentService_GetDeployedFleet_Hook);
  return hook_activity::monitor.Installed(hook_activity::Id::Queue, hooks.Commit());
}
} // namespace

void ResetQueueRecoveryTracking()
{ ClearRequests(); }

// Shared installers use CheckedEntry; macOS declines undersized native entries. Windows targets are unchanged.
const Feature kActionQueueRecovery{"ActionQueueRecovery",         &Config::Patches::actionqueuerecoveryhooks,
                                   InstallActionQueueRecovery,    nullptr,
                                   InstallRequirement::kOptional, ClearRequests};
const Feature kThinQueueProtection{"ThinQueueProtection", &Config::Patches::thinqueueprotectionhooks,
                                   InstallThinQueueProtection};
const Feature kQueueAddressGuard{"QueueAddressGuard", &Config::Patches::queueaddressguardhooks,
                                 InstallQueueAddressGuard};
