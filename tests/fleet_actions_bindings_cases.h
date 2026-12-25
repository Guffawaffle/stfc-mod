#pragma once

// Production fleet-action helper; only the native fleet method body and base-card decision are substituted.
#include "../src/mod/features/fleet_actions.cc"
#include "game/inventory.h"

namespace
{
FleetState                                         fleet_native_state          = FleetState::Docked;
bool                                               fleet_native_default_result = true;
std::vector<ActionBehaviour>                       fleet_native_requests;
std::vector<Action>                                fleet_native_keys;
std::optional<std::vector<Action>>                 fleet_native_down_keys;
bool                                               fleet_native_primary_mouse = false;
std::map<Il2CppClass*, std::vector<Il2CppObject*>> fleet_native_widgets;
std::map<Il2CppClass*, int>                        fleet_native_widget_reads;
std::string                                        fleet_native_saved_section, fleet_native_saved_key;
bool                                               fleet_native_saved_value = true;
config_edit::Value                                 fleet_native_saved_any{true}, fleet_native_session_any{true};
int                                                fleet_native_save_calls = 0, fleet_native_session_calls = 0;
std::string                                        fleet_native_session_section, fleet_native_session_key;
bool                                               fleet_native_capture       = false;
int64_t                                            fleet_native_target        = 100;
int                                                fleet_native_mines         = 0;
bool                                               fleet_native_mining_cycle  = false;
int                                                fleet_native_mining_cycles = 0;
std::optional<bool>                                fleet_native_mining_cargo;
struct FleetNativeVisibility {
  Il2CppObject    header;
  VisibilityState state = VisibilityState::Visible;
};
struct FleetNativeViewer {
  Il2CppObject           header;
  FleetNativeVisibility* visibility = nullptr;
};
void FleetNativeMine(MiningObjectViewerWidget*, const MethodInfo*)
{ ++fleet_native_mines; }
void FleetNativeHide(FleetNativeViewer* viewer, const MethodInfo*)
{ viewer->visibility->state = VisibilityState::Hidden; }
int64_t FleetNativeTarget(BattleTargetData*, const MethodInfo*)
{ return fleet_native_target; }
FleetState FleetNativeState(FleetPlayerData*, const MethodInfo*)
{ return fleet_native_state; }
bool FleetNativeRequest(FleetLocalViewController*, il2cpp::Object*, ActionType, int64_t, ActionBehaviour behaviour,
                        void*, const MethodInfo*)
{
  fleet_native_requests.push_back(behaviour);
  return behaviour == ActionBehaviour::Default ? fleet_native_default_result : true;
}
struct FleetMissionButton {
  Il2CppObject header;
  bool         interactable = true;
  int*         presses      = nullptr;
};
struct FleetMissionListener {
  Il2CppObject        header;
  FleetMissionButton* button = nullptr;
};
struct FleetMissionWidget {
  Il2CppObject          header;
  bool                  visible  = true;
  FleetMissionListener* listener = nullptr;
};
struct FleetGuardLoader;
struct FleetMissionNavigation {
  Il2CppObject        header;
  FleetMissionWidget* mission = nullptr;
  FleetNativeViewer*  course  = nullptr;
  FleetGuardLoader*   loader  = nullptr;
};
bool fleet_popup_tracking  = true;
bool fleet_mission_active  = true;
int  fleet_mission_presses = 0, fleet_normal_presses = 0;
bool FleetMissionActive(Il2CppObject*, const MethodInfo*)
{ return fleet_mission_active; }
SemaphoreButtonListener* FleetMissionListenerFor(FleetMissionWidget* widget, const MethodInfo*)
{ return reinterpret_cast<SemaphoreButtonListener*>(widget->listener); }
void FleetMissionPress(FleetMissionButton* button, const MethodInfo*)
{
  // Stand-in for the native Button.Press body, which owns its eligibility checks.
  if (button->interactable)
    ++fleet_mission_presses;
}
void FleetNormalPress(Il2CppObject*, const MethodInfo*)
{ ++fleet_normal_presses; }

struct FleetGuardWaves {
  Il2CppObject        header{};
  Il2CppArrayBounds*  bounds = nullptr;
  il2cpp_array_size_t length = 0;
  FleetNativeViewer*  item   = nullptr;
} fleet_guard_waves;
int           fleet_guard_scene_queries = 0;
Il2CppObject  fleet_guard_parent{};
Il2CppObject* FleetGuardParent(FleetNativeViewer*, const MethodInfo*)
{ return &fleet_guard_parent; }
il2cpp::Array<WaveDefenseObjectViewerWidget*>* FleetGuardWavesInScene(Il2CppReflectionType*, const MethodInfo*)
{
  ++fleet_guard_scene_queries;
  return reinterpret_cast<il2cpp::Array<WaveDefenseObjectViewerWidget*>*>(&fleet_guard_waves);
}

struct FleetGuardList {
  Il2CppObject header{};
  int32_t      count = 0, reads = 0;
  bool         throws = false;
};
struct FleetGuardQueue {
  Il2CppObject    header{};
  int64_t         fleet   = 999;
  FleetGuardList* actions = nullptr;
};
struct FleetGuardVector {
  Il2CppObject                    header{};
  Il2CppArrayBounds*              bounds = nullptr;
  il2cpp_array_size_t             size   = 2;
  std::array<FleetGuardQueue*, 2> items{};
};
struct FleetGuardManager {
  Il2CppObject      header{};
  FleetGuardVector* queues = nullptr;
};
struct FleetGuardPanel {
  Il2CppObject     header{};
  FleetPlayerData* fleet = nullptr;
};
struct FleetGuardBar {
  Il2CppObject     header{};
  FleetGuardPanel* panel = nullptr;
};
struct FleetGuardTarget {
  Il2CppObject  header{};
  Il2CppObject* deployed = nullptr;
  bool          station = false, own = false, valid = true;
  Il2CppString* user = nullptr;
};
Il2CppString* FleetGuardUser(FleetGuardTarget* target, const MethodInfo*)
{ return target->user; }
bool FleetGuardStation(FleetGuardTarget* target, const MethodInfo*)
{ return target->station; }
bool FleetGuardOwn(FleetGuardTarget* target, const MethodInfo*)
{ return target->own; }
bool FleetGuardValid(FleetGuardTarget* target, const MethodInfo*)
{ return target->valid; }
struct FleetGuardPoi {
  Il2CppObject header{};
  int64_t      id = 42;
};
struct FleetGuardContextData {
  Il2CppObject   header{};
  FleetGuardPoi* poi = nullptr;
  Il2CppString*  user = nullptr;
};
struct FleetGuardPreScan {
  Il2CppObject           header{};
  FleetNativeVisibility* visibility   = nullptr;
  Il2CppObject*          buttons      = nullptr;
  Il2CppObject*          queue_button = nullptr;
  FleetGuardContextData* context      = nullptr;
  FleetGuardTarget*      battle       = nullptr;
};
struct FleetGuardLoader {
  Il2CppObject       header{};
  FleetGuardPreScan* viewer = nullptr;
  FleetGuardPoi*     poi    = nullptr;
};
NavigationInteractionUIContext* FleetGuardCanvas(FleetMissionNavigation* nav, const MethodInfo*)
{ return reinterpret_cast<NavigationInteractionUIContext*>(nav->loader->viewer->context); }
struct FleetGuardQueueButton {
  Il2CppObject          header{};
  FleetMissionListener* listener = nullptr;
  Il2CppObject*         context  = nullptr;
};
Il2CppObject* FleetGuardButtonContext(FleetGuardQueueButton* button, const MethodInfo*)
{ return button->context; }
struct FleetGuardCourse {
  Il2CppObject           header{};
  FleetNativeVisibility* visibility = nullptr;
  FleetMissionListener*  join       = nullptr;
};
FleetGuardManager* fleet_guard_manager      = nullptr;
FleetGuardList*    fleet_guard_actions      = nullptr;
FleetGuardTarget*  fleet_guard_target       = nullptr;
Il2CppObject*      fleet_guard_hull         = nullptr;
int32_t            fleet_guard_index        = 0;
bool               fleet_guard_index_throws = false;
int                fleet_guard_enqueues = 0, fleet_guard_clears = 0, fleet_guard_scans = 0;

int32_t FleetGuardCount(FleetGuardList* list, const MethodInfo*)
{
  ++list->reads;
  if (list->throws)
    throw Il2CppExceptionWrapper(&thrown);
  return list->count;
}
int32_t FleetGuardIndex(FleetPlayerData*, const MethodInfo*)
{
  if (fleet_guard_index_throws)
    throw Il2CppExceptionWrapper(&thrown);
  return fleet_guard_index;
}
FleetPlayerData* FleetGuardSelected(FleetGuardPanel* panel, const MethodInfo*)
{ return panel->fleet; }
ActionQueueManager* FleetGuardInstance(const MethodInfo*)
{ return reinterpret_cast<ActionQueueManager*>(fleet_guard_manager); }
bool                fleet_guard_unlocked = true;
std::optional<bool> fleet_guard_full     = false;
FleetGuardPoi*      fleet_guard_rebind   = nullptr;
int                 fleet_guard_engages = 0, fleet_guard_cancels = 0;
void                FleetGuardCancel(FleetLocalViewController*, const MethodInfo*)
{ ++fleet_guard_cancels; }
HullType      fleet_guard_type = HullType::Destroyer;
Il2CppObject  fleet_guard_sections{};
Il2CppObject* FleetGuardSections(const MethodInfo*)
{ return &fleet_guard_sections; }
SectionID FleetGuardSection(Il2CppObject*, const MethodInfo*)
{ return SectionID::Navigation_System; }
void FleetGuardEngage(ScanEngageButtonsWidget*, const MethodInfo*)
{ ++fleet_guard_engages; }
bool FleetGuardUnlocked(ActionQueueManager*, const MethodInfo*)
{ return fleet_guard_unlocked; }
bool FleetGuardFull(ActionQueueManager*, FleetPlayerData*, const MethodInfo*)
{
  if (fleet_guard_rebind)
    ++fleet_guard_rebind->id;
  if (!fleet_guard_full)
    throw Il2CppExceptionWrapper(&thrown);
  return *fleet_guard_full;
}
void FleetGuardClear(ActionQueueManager*, FleetPlayerData*, const MethodInfo*)
{
  ++fleet_guard_clears;
  fleet_guard_actions->count = 0;
}
void FleetGuardEnqueue(FleetMissionButton* button, const MethodInfo*)
{
  if (button->interactable) {
    if (button->presses) {
      ++*button->presses;
      return;
    }
    ++fleet_guard_enqueues;
    ++fleet_guard_actions->count;
  }
}
BattleTargetData* FleetGuardContext(Il2CppObject*, const MethodInfo*)
{ return reinterpret_cast<BattleTargetData*>(fleet_guard_target); }
HullSpec* FleetGuardHull(FleetDeployedData*, const MethodInfo*)
{ return reinterpret_cast<HullSpec*>(fleet_guard_hull); }
HullType FleetGuardHullType(HullSpec*, const MethodInfo*)
{ return fleet_guard_type; }
void FleetGuardScan(ScanEngageButtonsWidget*, const MethodInfo*)
{ ++fleet_guard_scans; }

void FleetMissionCases()
{
  auto&       behaviour = Define("UnityEngine", "Behaviour", IL2CPP_TYPE_CLASS, &component_class);
  const auto& active =
      AddMethod(behaviour, "get_isActiveAndEnabled", reinterpret_cast<void*>(&FleetMissionActive), T(bool_class), {});
  AddProperty(behaviour, "isActiveAndEnabled", &active);
  auto& button = Define("UnityEngine.UI", "Button", IL2CPP_TYPE_CLASS, &behaviour);
  AddMethod(button, "Press", reinterpret_cast<void*>(&FleetMissionPress), T(void_class), {});
  auto& listener = Define("Digit.Client.UI", "SemaphoreButtonListener", IL2CPP_TYPE_CLASS, &component_class);
  AddField(listener, "_button", button, offsetof(FleetMissionListener, button));
  auto& mission = Define("Digit.Prime.Navigation", "MissionLocationWidget", IL2CPP_TYPE_CLASS, &behaviour);
  AddField(mission, "_isVisible", bool_class, offsetof(FleetMissionWidget, visible));
  const auto& getter =
      AddMethod(mission, "get_SetCourseButton", reinterpret_cast<void*>(&FleetMissionListenerFor), T(listener), {});
  AddProperty(mission, "SetCourseButton", &getter);
  auto& visibility = Define("Digit.Client.UI", "VisibilityController", IL2CPP_TYPE_CLASS, &object_class);
  AddField(visibility, "_state", int_class, offsetof(FleetNativeVisibility, state));
  auto& course = Define("Digit.Prime.Navigation", "SetCourseWidget", IL2CPP_TYPE_CLASS, &behaviour);
  AddField(course, "_visibilityController", visibility, offsetof(FleetNativeViewer, visibility));
  auto& navigation =
      Define("Digit.Prime.Navigation", "NavigationInteractionUIViewController", IL2CPP_TYPE_CLASS, &component_class);
  AddField(navigation, "_missionLocationWidget", mission, offsetof(FleetMissionNavigation, mission));
  AddField(navigation, "_setCourseWidget", course, offsetof(FleetMissionNavigation, course));
  AddMethod(navigation, "OnSetCourseButtonClick", reinterpret_cast<void*>(&FleetNormalPress), T(void_class), {});
  FleetMissionButton     native_button{{&button.klass}};
  FleetMissionListener   native_listener{{&listener.klass}, &native_button};
  FleetMissionWidget     native_mission{{&mission.klass}, true, &native_listener};
  FleetNativeVisibility  native_visibility{{&visibility.klass}, VisibilityState::Hidden};
  FleetNativeViewer      native_course{{&course.klass}, &native_visibility};
  FleetMissionNavigation native_navigation{{&navigation.klass}, &native_mission, &native_course};
  fleet_native_widgets[&navigation.klass]               = {&native_navigation.header};
  auto* fleet                                           = reinterpret_cast<FleetPlayerData*>(&identity_fleet);
  Config::Get().control.primary_requires_visible_target = true;
  Require(ActOnViewer({.primary = true}, fleet) && fleet_mission_presses == 1 && fleet_normal_presses == 0,
          "visible mission GO uses its native button while the ordinary set-course card is hidden");
  Require(!ActOnViewer({.secondary = true}, fleet) && fleet_mission_presses == 1,
          "secondary action does not fly to a mission marker");
  native_button.interactable = false;
  Require(ActOnViewer({.primary = true}, fleet) && fleet_mission_presses == 1 && fleet_normal_presses == 0,
          "native rejection of mission GO cannot fall through to ordinary navigation");
  native_button.interactable = true;
  native_mission.listener    = nullptr;
  Require(ActOnViewer({.primary = true}, fleet) && fleet_mission_presses == 1 && fleet_normal_presses == 0,
          "visible mission without a button cannot reuse a stale ordinary destination");
  native_mission.listener = &native_listener;
  native_mission.visible  = false;
  Require(!ActOnViewer({.primary = true}, fleet) && fleet_mission_presses == 1,
          "hidden mission widget does not activate its retained GO button");
  native_mission.visible = true;
  fleet_mission_active   = false;
  Require(!ActOnViewer({.primary = true}, fleet) && fleet_mission_presses == 1,
          "inactive mission widget does not activate its retained GO button");
  fleet_mission_active    = true;
  native_mission.visible  = false;
  native_visibility.state = VisibilityState::Visible;
  Require(ActOnViewer({.primary = true}, fleet) && fleet_normal_presses == 1 && fleet_mission_presses == 1,
          "ordinary visible set-course navigation keeps its own native handler");
  std::cout << "Mission marker primary action and ordinary navigation passed\n";
}

// Shared with the chat pointer cases so mouse Repair goes through the real cached-hit lookup.
FakeClass& BindCachedRaycast();
void SetCachedRaycastHit(unity::GameObject* hit, bool failed = false);

void FleetSpeedupCases(FakeClass& popup, FakeClass& generic_button, FakeClass& button, FakeClass& listener,
                       FakeClass& action_type, FakeClass& behaviour, FakeClass& native_behaviour, FleetGuardPanel& panel)
{
  struct Popup {
    Il2CppObject           header;
    FleetGuardQueueButton* speedup;
    Il2CppObject*          context;
  };
  auto& canvas  = Define("Digit.Client.UI", "CanvasController", IL2CPP_TYPE_CLASS, &component_class);
  auto& manager = Define("Digit.Client.UI", "ScreenManager", IL2CPP_TYPE_CLASS, &component_class);
  auto& context = Define("Digit.Prime.Inventories", "InventoryUsePopupContext", IL2CPP_TYPE_CLASS, &object_class);
  static Il2CppObject  owner{&canvas.klass}, overlay{&canvas.klass};
  static Il2CppObject* visible_context = nullptr;
  auto                 canvas_context  = +[](Il2CppObject*, const MethodInfo*) { return visible_context; };
  AddMethod(canvas, "get_Context", reinterpret_cast<void*>(canvas_context), T(object_class), {});
  AddProperty(canvas, "Context", canvas.methods.back());
  static bool   covered               = false;
  static Popup* release_during_lookup = nullptr;
  static FleetGuardQueueButton* detach_listener       = nullptr;
  static int32_t                owner_priority        = 2;
  auto          parent                = +[](Il2CppObject*, Il2CppReflectionType*, const MethodInfo*) { return &owner; };
  auto          top                   = +[](int32_t priority, bool, const MethodInfo*) -> Il2CppObject* {
    if (release_during_lookup)
      release_during_lookup->context = nullptr;
    if (detach_listener)
      detach_listener->listener = nullptr;
    if (covered && priority == 3)
      return &overlay;
    return priority == owner_priority ? &owner : nullptr;
  };
  auto transition = +[](Il2CppObject*, const MethodInfo*) { return false; };
  auto current    = +[](Popup* view, const MethodInfo*) { return view->context; };
  AddMethod(manager, "GetTopCanvas", reinterpret_cast<void*>(top), T(canvas), {T(int_class), T(bool_class)},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddMethod(canvas, "get_InTransition", reinterpret_cast<void*>(transition), T(bool_class), {});
  AddMethod(canvas, "get_Visible", reinterpret_cast<void*>(&FleetMissionActive), T(bool_class), {});
  AddProperty(canvas, "Visible", canvas.methods.back());
  AddMethod(popup, "GetComponentInParent", reinterpret_cast<void*>(parent), T(canvas), {T(type_class)});
  AddMethod(popup, "get_CanvasContext", reinterpret_cast<void*>(current), T(context), {});
  AddProperty(popup, "CanvasContext", popup.methods.back());
  AddField(popup, "_oneClickSpeedupButton", generic_button, offsetof(Popup, speedup));
  AddMethod(generic_button, "get_Interactable", reinterpret_cast<void*>(&FleetMissionActive), T(bool_class), {});
  AddProperty(generic_button, "Interactable", generic_button.methods.back());
  AddMethod(button, "IsInteractable", reinterpret_cast<void*>(&FleetMissionActive), T(bool_class), {});

  int                   presses = 0;
  FleetMissionButton    target{{&button.klass}, true, &presses};
  FleetMissionListener  action{{&listener.klass}, &target};
  FleetGuardQueueButton speedup{{&generic_button.klass}, &action};
  Il2CppObject          data{&context.klass}, rebound{&context.klass};
  visible_context = &data;
  Popup                 first{{&popup.klass}, &speedup, &data}, second = first;
  auto&                 views = fleet_native_widgets[&popup.klass];
  views                       = {&first.header, &second.header};
  Require(PressSpeedupPopup(false) == SpeedupPress::kBlocked, "two visible speedups are ambiguous");
  views.pop_back();
  covered = true;
  Require(PressSpeedupPopup(false) == SpeedupPress::kBlocked, "a covered speedup cannot spend tokens");
  covered       = false;
  first.speedup = nullptr;
  Require(PressSpeedupPopup(false) == SpeedupPress::kAbsent, "a pooled non-speedup popup is ignored");
  first.speedup         = &speedup;
  release_during_lookup = &first;
  Require(PressSpeedupPopup(false) == SpeedupPress::kBlocked && !first.context,
          "a popup released during foreground checks cannot spend tokens");
  release_during_lookup = nullptr;
  Require(PressSpeedupPopup(false) == SpeedupPress::kBlocked, "an unbound speedup cannot spend tokens");
  first.context = &rebound;
  detach_listener = &speedup;
  Require(PressSpeedupPopup(false) == SpeedupPress::kBlocked && !speedup.listener,
          "a popup cannot spend through a listener detached during foreground checks");
  detach_listener  = nullptr;
  speedup.listener = &action;
  Require(presses == 0 && PressSpeedupPopup(false) == SpeedupPress::kPressed && presses == 1,
          "a rebound foreground speedup still presses once");

  // Drive the real Repair/Recall dispatch and maintenance tick with a fake foreground repair.
  auto& application = Define("UnityEngine", "Application", IL2CPP_TYPE_CLASS, &object_class);
  auto  focused     = +[](const MethodInfo*) { return true; };
  AddMethod(application, "get_isFocused", reinterpret_cast<void*>(focused), T(bool_class), {},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  auto& job_interface = Define("Digit.PrimeServer.Models", "IJob", IL2CPP_TYPE_CLASS, &object_class);
  auto& job_class     = Define("Digit.PrimeServer.Models", "Job", IL2CPP_TYPE_CLASS, &object_class);
  static std::array<Il2CppClass*, 1> interfaces{&job_interface.klass};
  job_class.klass.implementedInterfaces = interfaces.data();
  job_class.klass.interfaces_count      = 1;
  auto&               fleets = Define("Digit.Prime.FleetManagement", "FleetsManager", IL2CPP_TYPE_CLASS, &object_class);
  auto&               state  = Define("Digit.PrimeServer.Models", "JobState", IL2CPP_TYPE_VALUETYPE, nullptr, 4);
  state.is_enum              = true;
  AddField(state, "value__", int_class, sizeof(Il2CppObject));
  auto&               time  = Define("System", "TimeSpan", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(unity::TimeSpan));
  auto&               price = Define("Digit.PrimeServer.Models", "ResourceCostData", IL2CPP_TYPE_CLASS, &object_class);
  auto&               resource = Define("Digit.PrimeServer.Models", "ResourceData", IL2CPP_TYPE_CLASS, &object_class);
  static Il2CppObject quote{&price.klass}, required{&resource.klass};
  static int32_t      job_id = 11;
  static int64_t      ticks = 600LL * 10'000'000, amount = 10;
  static bool         has_quote = true, speedups = true, is_repair = true;
  auto                read_id        = +[](Il2CppObject*, const MethodInfo*) { return job_id; };
  auto                read_remaining = +[](Il2CppObject*, const MethodInfo*) { return unity::TimeSpan{ticks}; };
  auto                read_speedup   = +[](Il2CppObject*, const MethodInfo*) { return speedups; };
  auto                read_repair    = +[](Il2CppObject*, const MethodInfo*) { return is_repair; };
  auto                read_quote     = +[](Il2CppObject*, const MethodInfo*) { return has_quote ? &quote : nullptr; };
  auto                read_cost      = +[](Il2CppObject*, const MethodInfo*) { return &required; };
  static bool         detach_job     = false;
  auto                read_amount    = +[](Il2CppObject*, const MethodInfo*) {
    if (detach_job)
      instant_repair.job = nullptr;
    return amount;
  };
  AddMethod(fleet_data_class, "get_IsInArena", reinterpret_cast<void*>(&RepairInArena), T(bool_class), {});
  AddMethod(job_class, "get_Id", reinterpret_cast<void*>(read_id), T(int_class), {});
  AddMethod(job_class, "get_State", reinterpret_cast<void*>(&RepairJobState), T(state), {});
  AddMethod(job_class, "get_CanSpeedupJob", reinterpret_cast<void*>(read_speedup), T(bool_class), {});
  AddMethod(job_class, "get_IsRepairFleetJob", reinterpret_cast<void*>(read_repair), T(bool_class), {});
  AddMethod(job_class, "get_RemainingTime", reinterpret_cast<void*>(read_remaining), T(time), {});
  AddMethod(job_class, "GetInstantCost", reinterpret_cast<void*>(read_quote), T(price), {});
  AddMethod(price, "get_Cost", reinterpret_cast<void*>(read_cost), T(resource), {});
  AddMethod(resource, "get_Amount", reinterpret_cast<void*>(read_amount), T(long_class), {});
  instant_repair.state = JobState::Active;
  static Il2CppObject fleets_instance{&fleets.klass};
  auto                instance = +[](const MethodInfo*) { return &fleets_instance; };
  auto request = +[](FleetsManager*, FleetPlayerData* fleet, ActionType type, int64_t, ActionBehaviour flags,
                     il2cpp::Object*, const MethodInfo*) {
    Require(fleet == instant_repair.context && type == ActionType::Repair, "request targets the selected repair");
    fleet_native_requests.push_back(flags);
    return false; // Client 283 returns false even after forwarding this request to the job manager.
  };
  AddMethod(fleets, "get_Instance", reinterpret_cast<void*>(instance), T(fleets), {},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddProperty(fleets, "Instance", fleets.methods.back());
  AddMethod(fleets, "RequestAction", reinterpret_cast<void*>(request), T(bool_class),
            {T(fleet_data_class), T(action_type), T(long_class), T(behaviour), T(object_class)});
  auto& job_type   = Define("Digit.PrimeServer.Models", "JobType", IL2CPP_TYPE_VALUETYPE, nullptr, 4);
  job_type.is_enum = true;
  AddField(job_type, "value__", int_class, sizeof(Il2CppObject));
  AddMethod(fleet_data_class, "GetActionJob", reinterpret_cast<void*>(&RepairActionJob), T(job_interface),
            {T(action_type)});
  auto& drifted = Define("Game", "DriftedRepairFleet", IL2CPP_TYPE_CLASS, &object_class);
  AddMethod(drifted, "GetActionJob", reinterpret_cast<void*>(&RepairActionJob), T(intptr_class), {T(action_type)});
  // Bound calls cache FleetPlayerData's method. Resolve the changed declaration directly.
  using JobResult = decltype(IJob::ForRepair(nullptr).value);
  Require(il2cpp::detail::MethodCall<il2cpp::Object*(ActionType)>::Resolve(&drifted.klass, "GetActionJob", false)
              && !il2cpp::detail::MethodCall<JobResult(ActionType)>::Resolve(&drifted.klass, "GetActionJob", false),
          "an IntPtr return matches an untyped pointer but must never be rooted as a repair job");
  using JobType                     = InventoryUsePopupContext::JobType;
  static JobType       kind         = JobType::RepairFleet;
  static Il2CppObject* popup_job    = nullptr;
  static Il2CppObject* popup_target = nullptr;
  auto                 read_kind    = +[](Il2CppObject*, const MethodInfo*) { return kind; };
  auto                 read_job     = +[](Il2CppObject*, const MethodInfo*) { return popup_job; };
  auto                 read_target  = +[](Il2CppObject*, const MethodInfo*) { return popup_target; };
  AddMethod(context, "get_JobType", reinterpret_cast<void*>(read_kind), T(job_type), {});
  AddMethod(context, "get_ActionableJob", reinterpret_cast<void*>(read_job), T(job_class), {});
  AddProperty(context, "ActionableJob", context.methods.back());
  AddMethod(context, "get_Target", reinterpret_cast<void*>(read_target), T(object_class), {});
  AddProperty(context, "Target", context.methods.back());
  Il2CppObject job{&job_class.klass}, other{&job_class.klass};
  struct Details {
    Il2CppObject  header;
    Il2CppObject* job;
    Il2CppObject* inventory;
  };
  auto& details = Define("Digit.Prime.Inventories", "OneClickSpeedupUseContext", IL2CPP_TYPE_CLASS, &object_class);
  auto& confirm =
      Define("Digit.Prime.Inventories", "OneClickSpeedupUseViewController", IL2CPP_TYPE_CLASS, &native_behaviour);
  AddField(details, "_targetAsIJob", job_class, offsetof(Details, job));
  AddField(details, "_inventoryUsePopupContext", context, offsetof(Details, inventory));
  AddField(confirm, "_confirmUseButton", generic_button, offsetof(Popup, speedup));
  AddMethod(confirm, "get_CanvasContext", reinterpret_cast<void*>(current), T(details), {});
  AddProperty(confirm, "CanvasContext", confirm.methods.back());
  AddMethod(confirm, "GetComponentInParent", reinterpret_cast<void*>(parent), T(canvas), {T(type_class)});
  static Il2CppObject canvas_object{&game_object_class.klass};
  static Popup*       child_view = nullptr;
  auto                get_object = +[](Il2CppObject*, const MethodInfo*) { return &canvas_object; };
  auto get_child = +[](Il2CppObject*, Il2CppReflectionType*, bool, const MethodInfo*) { return child_view; };
  AddMethod(component_class, "get_gameObject", reinterpret_cast<void*>(get_object), T(game_object_class), {});
  AddProperty(component_class, "gameObject", component_class.methods.back());
  AddMethod(game_object_class, "GetComponentInChildren", reinterpret_cast<void*>(get_child), T(component_class),
            {T(type_class), T(bool_class)});
  int                   confirmations = 0;
  FleetMissionButton    ok{{&button.klass}, true, &confirmations};
  static FleetMissionButton* hit_button = nullptr;
  auto button_parent = +[](unity::GameObject*, Il2CppReflectionType* type, bool inactive, const MethodInfo*) {
    return !inactive && type == unity::Button::Class::TypeObject() ? hit_button : nullptr;
  };
  AddMethod(game_object_class, "GetComponentInParent", reinterpret_cast<void*>(button_parent), T(component_class),
            {T(type_class), T(bool_class)});
  unity::GameObject hit{};
  hit.klass = &game_object_class.klass;
  SetCachedRaycastHit(&hit);
  FleetMissionListener  ok_action{{&listener.klass}, &ok};
  FleetGuardQueueButton ok_widget{{&generic_button.klass}, &ok_action};
  Details               cost{{&details.klass}, &job, &rebound};
  Popup                 cost_view{{&confirm.klass}, &ok_widget, &cost.header};
  auto*        fleet     = reinterpret_cast<FleetPlayerData*>(&identity_fleet);
  instant_repair.context = fleet;
  instant_repair.job     = reinterpret_cast<IJob*>(&job);
  popup_target = popup_job = &job;
  fleet_native_requests.clear();
  fleet_native_state = FleetState::Repairing;
  auto& control      = Config::Get().control;
  Require(!control.repair_speedups, "repair speedups default off");
  fleet_native_keys = {Action::kActionRepair, Action::kActionRecall};
  FleetActionShortcuts();
  Require(presses == 1 && !pending_repair_shortcut, "disabled Repair never spends on a popup");
  fleet_native_requests.clear();
  control.repair_speedups = true;
  views.clear();
  owner_priority = -2; // No dialog yet.
  fleet_native_down_keys.emplace();
  ++input_frame;
  BeginRepairShortcut(fleet);
  Require(pending_repair_shortcut.has_value(), "the selected repair can await its popup");
  AdvanceRepairShortcut();
  constexpr auto confirmation = static_cast<ActionBehaviour>(
      std::to_underlying(ActionBehaviour::Speedup) | std::to_underlying(ActionBehaviour::RequestConfirmation));
  Require(fleet_native_requests == std::vector{confirmation} && presses == 1, "request opens a confirmation only");
  fleet_native_requests.clear();
  owner_priority = 2;
  views.push_back(&first.header);
  ++input_frame;
  AdvanceRepairShortcut();
  Require(!pending_repair_shortcut && presses == 1, "waiting without a press cannot accept a new popup");
  FleetActionShortcuts();
  Require(presses == 1, "holding Repair cannot accept a popup");
  fleet_native_down_keys.reset();
  const auto previous_frame = input_frame;
  input_frame               = -1;
  Require(FleetActionShortcuts() && presses == 1, "unavailable input frame cannot confirm a repair");
  input_frame                = previous_frame + 1;
  fleet_native_primary_mouse = true;
  hit_button                 = &ok;
  Require(FleetActionShortcuts() && presses == 1, "a mouse Repair away from the one-click button cannot spend");
  fleet_native_primary_mouse = false;
  ++input_frame;
  covered = true;
  Require(FleetActionShortcuts() && presses == 1, "covered repair popup owns R without spending");
  covered = false;
  Require(FleetActionShortcuts() && presses == 1, "uncovering the popup cannot reuse the same Repair press");
  ++input_frame;
  popup_job = &other;
  Require(FleetActionShortcuts() && presses == 1, "another repair job cannot spend");
  ++input_frame;
  popup_job    = &job;
  popup_target = &other;
  Require(FleetActionShortcuts() && presses == 1, "a different action target cannot spend");
  ++input_frame;
  popup_target = &job;
  kind         = static_cast<JobType>(11);
  Require(FleetActionShortcuts() && presses == 1, "a non-repair speedup cannot spend through R");
  ++input_frame;
  kind = JobType::RepairFleet;
  Require(FleetActionShortcuts() && presses == 2 && !pending_repair_shortcut,
          "fresh R on the selected repair presses one-click once without queuing another paid action");
  AdvanceRepairShortcut();
  Require(FleetActionShortcuts() && presses == 2 && !pending_repair_shortcut,
          "a second Update in the same input frame cannot repeat one-click or queue a paid action");
  ++input_frame;
  fleet_native_down_keys.emplace();
  AdvanceRepairShortcut(next_free_repair_check);
  Require(presses == 2 && !pending_repair_shortcut, "a lingering popup cannot spend again on a later frame");
  fleet_native_down_keys.reset();
  ++input_frame;
  popup_target = &identity_fleet.header;
  Require(FleetActionShortcuts() && presses == 3 && !pending_repair_shortcut && fleet_native_requests.empty(),
          "a fleet-targeted popup for the same job consumes R without help or recall");
  views.clear();
  // Details can open during the same input frame and can outlive the use popup.
  visible_context = &cost.header;
  child_view      = &cost_view;
  Require(FleetActionShortcuts() && confirmations == 0, "the previous Repair edge cannot accept Details");
  owner_priority = -2;
  BeginRepairShortcut(fleet);
  Require(pending_repair_shortcut.has_value(), "the navigation edge test starts with a pending request");
  ++input_frame;
  AdvanceRepairShortcut(next_free_repair_check);
  Require(!pending_repair_shortcut && fleet_native_requests.empty(),
          "a Repair edge outside anyKeyDown cancels the pending request before shortcut dispatch");
  ResetRepairShortcut();

  owner_priority = 2;
  BeginRepairShortcut(fleet);
  ++input_frame;
  fleet_native_down_keys.emplace();
  AdvanceRepairShortcut();
  Require(!pending_repair_shortcut && fleet_native_requests.empty() && !confirmations,
          "the free finish cannot press OK or advance behind Details");
  // A notification can replace Details at the top of the same Dialog layer after the use view has closed.
  visible_context = &overlay;
  BeginRepairShortcut(fleet);
  ++input_frame;
  AdvanceRepairShortcut();
  Require(!pending_repair_shortcut && fleet_native_requests.empty() && !confirmations,
          "an obscured Details dialog cannot trigger another speedup request");
  fleet_native_down_keys.reset();
  ++input_frame;
  Require(FleetActionShortcuts() && !pending_repair_shortcut && fleet_native_requests.empty() && !confirmations,
          "Repair cannot reach help or recall behind a same-layer notification");
  visible_context = &cost.header;
  panel.fleet = nullptr;
  ++input_frame;
  Require(FleetActionShortcuts() && !confirmations, "Details cannot spend after losing the selected ship");
  panel.fleet = fleet;
  views.push_back(&first.header);
  cost.job = &other;
  ++input_frame;
  Require(FleetActionShortcuts() && !confirmations && presses == 3, "unrelated Details blocks the popup below");
  cost.job  = &job;
  popup_job = &other;
  ++input_frame;
  Require(FleetActionShortcuts() && !confirmations, "Details requires the same repair in the inventory context");
  popup_job = &job;
  views.clear();
  covered = true;
  ++input_frame;
  Require(FleetActionShortcuts() && !confirmations, "covered Details cannot confirm a repair");
  covered                    = false;
  fleet_native_primary_mouse = true;
  hit_button                 = &target;
  ++input_frame;
  Require(FleetActionShortcuts() && !confirmations, "a mouse shortcut away from OK cannot accept Details");
  fleet_native_primary_mouse = false;
  cost_view.context          = nullptr;
  ++input_frame;
  Require(FleetActionShortcuts() && !confirmations, "an unbound Details controller cannot press OK");
  cost_view.context = &cost.header;
  ++input_frame;
  Require(FleetActionShortcuts() && confirmations == 1 && presses == 3 && !pending_repair_shortcut,
          "fresh Repair accepts only OK on the selected repair's Details");
  Require(FleetActionShortcuts() && confirmations == 1, "the same frame cannot press OK twice");
  auto finish_after_close = [&] {
    owner_priority = -2; // No dialog.
    fleet_native_down_keys.emplace();
    ++input_frame;
    ++job_id;
    ticks  = 100LL * 10'000'000;
    amount = 5;
    AdvanceRepairShortcut(next_free_repair_check);
    Require(fleet_native_requests.empty(), "a delayed paid quote cannot reopen speedups after Smart or OK");
    amount = 0;
    AdvanceRepairShortcut(next_free_repair_check);
    AdvanceRepairShortcut(next_free_repair_check);
    Require(fleet_native_requests == std::vector{confirmation} && confirmations == 1,
            "closing the last popup permits exactly one free finish without pressing OK again");
    fleet_native_requests.clear();
    fleet_native_down_keys.reset();
    owner_priority = 2;
  };
  finish_after_close();
  visible_context = &data;
  child_view      = nullptr;

  panel.fleet       = nullptr;
  kind              = static_cast<JobType>(11);
  fleet_native_keys = {Action::kActionRepair, Action::kActionPrimary};
  views.push_back(&first.header);
  ++input_frame;
  Require(FleetActionShortcuts() && presses == 3 && !pending_repair_shortcut,
          "without a selected fleet, shared Repair and Primary cannot spend on a non-repair popup");
  Require(PressRepairSpeedup(nullptr, true) == SpeedupPress::kBlocked && presses == 3,
          "a missing fleet cannot authorize a repair press even when apply is requested");
  ++input_frame;
  fleet_popup_tracking = false;
  Require(FleetActionShortcuts() && presses == 3, "an untracked dialog still blocks the shared shortcut");
  fleet_popup_tracking = true;
  ++input_frame;
  fleet_native_keys = {Action::kActionPrimary};
  Require(FleetActionShortcuts() && presses == 4, "Primary alone still accepts a foreground speedup without a fleet");
  views.clear();
  owner_priority = -2;
  ++input_frame;
  fleet_native_keys = {Action::kActionRepair, Action::kActionPrimary};
  const auto reads  = fleet_native_widget_reads[&popup.klass];
  Require(!FleetActionShortcuts() && presses == 4, "no popup leaves the shared shortcut available");
  Require(fleet_native_widget_reads[&popup.klass] == reads + 1, "Primary does not recheck a shared Repair press");
  panel.fleet = fleet;
  Require(PressSpeedupPopup(false) == SpeedupPress::kAbsent, "a released popup is no longer a target");

  owner_priority             = 2;
  kind                       = JobType::RepairFleet;
  fleet_native_keys          = {Action::kActionRepair};
  fleet_native_primary_mouse = true;
  hit_button                 = &target;
  views.push_back(&first.header);
  ++input_frame;
  Require(FleetActionShortcuts() && presses == 5 && !pending_repair_shortcut,
          "mouse Repair over Smart Speed-Up can use it before skipped Details");
  views.clear();
  finish_after_close();
  visible_context = &cost.header;
  child_view      = &cost_view;
  hit_button      = &ok;
  ++input_frame;
  Require(FleetActionShortcuts() && confirmations == 2 && presses == 5 && !pending_repair_shortcut,
          "mouse Repair over OK can accept Details");
  ResetRepairShortcut();
  fleet_native_primary_mouse = false;
  visible_context            = &data;
  child_view                 = nullptr;
  hit_button                 = nullptr;
  SetCachedRaycastHit(nullptr);

  fleet_popup_tracking = false;
  fleet_native_keys    = {Action::kActionRepair, Action::kActionRecall};
  ++input_frame;
  Require(FleetActionShortcuts() && presses == 5 && fleet_native_requests.empty() && !pending_repair_shortcut,
          "an untracked dialog blocks Repair and Recall behind it");

  // A mouse-started repair has no shortcut state. Only the selected job and the live quote count.
  fleet_popup_tracking = true;
  owner_priority       = -2;
  fleet_native_keys.clear();
  fleet_native_down_keys.emplace();
  ++input_frame;
  ++job_id;
  auto poll_free = [&] { AdvanceRepairShortcut(next_free_repair_check); };
  ticks          = 300LL * 10'000'000;
  poll_free();
  --ticks;
  amount = 1;
  poll_free();
  amount = -1;
  poll_free();
  amount    = 0;
  has_quote = false;
  poll_free();
  has_quote = true;
  speedups  = false;
  poll_free();
  speedups  = true;
  is_repair = false;
  poll_free();
  is_repair               = true;
  instant_repair.in_arena = true;
  poll_free();
  instant_repair.in_arena = false;
  instant_repair.state    = JobState::Complete;
  poll_free();
  instant_repair.state = JobState::Active;
  detach_job           = true;
  poll_free();
  detach_job              = false;
  instant_repair.job      = reinterpret_cast<IJob*>(&job);
  control.repair_speedups = false;
  poll_free();
  control.repair_speedups = true;
  owner_priority          = 2;
  visible_context         = &cost.header;
  poll_free();
  owner_priority  = 5; // Stock message box above Dialog, without an inventory popup.
  visible_context = &overlay;
  poll_free();
  Require(fleet_native_requests.empty(), "a stock message box must pause a free finish from the ship panel");
  owner_priority = -2;
  panel.fleet    = nullptr;
  poll_free();
  Require(fleet_native_requests.empty() && presses == 5 && confirmations == 2,
          "the boundary, paid or missing price, disabled actions, other jobs, Details and deselection cannot finish");
  panel.fleet = fleet;
  poll_free();
  panel.fleet = nullptr;
  poll_free();
  panel.fleet = fleet;
  poll_free();
  Require(fleet_native_requests == std::vector{confirmation}, "countdown just below five minutes finishes only once");
  ++job_id;
  ticks = 0;
  poll_free();
  Require(fleet_native_requests.size() == 1, "no action on a finished timer");
  ticks = 10'000'000;
  poll_free();
  Require(fleet_native_requests == std::vector{confirmation, confirmation},
          "a new mouse-started repair on the same ship can finish without a shortcut");
  fleet_native_requests.clear();

  // Leave the use popup open while the price changes. No new key or mouse press is needed.
  ++job_id;
  ticks          = 282LL * 10'000'000;
  owner_priority = 2;
  first.context = visible_context = &data;
  popup_target = popup_job = &job;
  views                    = {&first.header};
  amount                   = 1;
  poll_free();
  BeginRepairShortcut(fleet);
  poll_free();
  Require(fleet_native_requests.empty() && !pending_repair_shortcut,
          "a paid popup stays manual even with a pending request to open speedups");
  amount          = 0;
  visible_context = &cost.header;
  poll_free();
  visible_context = &overlay;
  poll_free();
  visible_context = &data;
  covered         = true;
  poll_free();
  covered              = false;
  fleet_popup_tracking = false;
  poll_free();
  fleet_popup_tracking = true;
  views.push_back(&second.header);
  poll_free();
  views.pop_back();
  kind = static_cast<JobType>(11);
  poll_free();
  kind      = JobType::RepairFleet;
  popup_job = &other;
  poll_free();
  popup_job    = &job;
  popup_target = &other;
  poll_free();
  popup_target          = &job;
  release_during_lookup = &first;
  poll_free();
  release_during_lookup = nullptr;
  Require(!first.context && fleet_native_requests.empty() && presses == 5 && confirmations == 2,
          "covered, ambiguous, untracked, unrelated or released popups cannot advance even a free repair");
  first.context = &data;
  poll_free();
  poll_free();
  Require(fleet_native_requests == std::vector{confirmation} && presses == 5 && confirmations == 2,
          "the selected job finishes once with its popup still open, without pressing Smart or OK");
  views.clear();
  owner_priority = -2;
  poll_free();
  Require(fleet_native_requests.size() == 1 && free_repair_observation,
          "closing the popup cannot request the same free finish again or signal completion");
  fleet_native_state = FleetState::Docked;
  poll_free();
  Require(!free_repair_observation && fleet_native_requests.size() == 1,
          "the selected ship returning to dock ends the observation without another action");
  fleet_native_state = FleetState::Repairing;
  ++job_id;
  owner_priority         = 1;
  views                  = {&first.header};
  popup_target           = &identity_fleet.header;
  next_free_repair_check = RepairShortcutClock::now(); // Align the poll with the next live shortcut press.
  poll_free();
  Require(fleet_native_requests == std::vector{confirmation, confirmation} && presses == 5 && confirmations == 2,
          "a foreground fleet-targeted popup also allows Free for the selected job");
  views.clear();
  owner_priority = -2;
  BeginRepairShortcut(fleet);
  AdvanceRepairShortcut();
  Require(fleet_native_requests.size() == 2 && !pending_repair_shortcut && free_repair_observation,
          "a fresh press cannot duplicate an in-flight free finish");
  free_repair_observation->sent -= std::chrono::seconds(11);
  poll_free();
  poll_free();
  Require(!free_repair_observation && fleet_native_requests.size() == 2,
          "an unconfirmed repair expires without retrying");
  fleet_native_keys = {Action::kActionRepair};
  fleet_native_down_keys.reset();
  ++input_frame;
  FleetActionShortcuts();
  Require(pending_repair_shortcut.has_value(), "a fresh Repair press can recover a timed-out request");
  fleet_native_keys.clear();
  fleet_native_down_keys.emplace();
  ++input_frame;
  AdvanceRepairShortcut();
  poll_free();
  Require(fleet_native_requests == std::vector{confirmation, confirmation, ActionBehaviour::AskHelp, confirmation}
              && !pending_repair_shortcut && presses == 5 && confirmations == 2,
          "explicit retry keeps the normal help request and submits only one new free finish");
  fleet_native_requests.clear();
  ++job_id;
  poll_free();
  Require(free_repair_observation.has_value(), "a new repair starts its own observation");
  panel.fleet = nullptr;
  poll_free();
  panel.fleet = fleet;
  Require(!free_repair_observation && fleet_native_requests.size() == 1,
          "losing selection cannot carry a completion observation to another ship");
  views.clear();
  fleet_native_requests.clear();
  fleet_native_down_keys.reset();
  owner_priority          = 2;
  fleet_popup_tracking    = false;
  control.repair_speedups = false;
  fleet_native_keys.clear();
  instant_repair = {};
  popup_job = popup_target = nullptr;
  visible_context = &overlay;
  Require(PressSpeedupPopup(false) == SpeedupPress::kBlocked,
          "an unrelated top dialog cannot rule out a covered speedup when tracking failed");
  owner_priority  = 1;
  visible_context = nullptr;
  Require(PressSpeedupPopup(false) == SpeedupPress::kBlocked, "unknown canvas ownership blocks Primary");
  visible_context = &data;
  Require(PressSpeedupPopup(false) == SpeedupPress::kBlocked, "an untracked use popup still owns Primary");
  visible_context = &overlay;
  Require(PressSpeedupPopup(false) == SpeedupPress::kAbsent, "known unrelated canvases leave Primary available");
  owner_priority  = 2;
  visible_context = nullptr;
  Require(PressRepairSpeedup(reinterpret_cast<FleetPlayerData*>(&identity_fleet), true) == SpeedupPress::kBlocked,
          "missing popup tracking stops a requested repair chain");
  fleet_popup_tracking = true;
}

void FleetNativeCases()
{
  // Install the system section before the first navigation call caches the Hub binding.
  auto& hub      = Define("Digit.Client.Core", "Hub", IL2CPP_TYPE_CLASS, &object_class);
  auto& sections = Define("Digit.Client.Sections", "SectionManager", IL2CPP_TYPE_CLASS, &object_class);
  AddMethod(hub, "get_SectionManager", reinterpret_cast<void*>(&FleetGuardSections), T(sections), {},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddProperty(hub, "SectionManager", hub.methods.back());
  AddMethod(sections, "get_CurrentSection", reinterpret_cast<void*>(&FleetGuardSection), T(int_class), {});
  AddProperty(sections, "CurrentSection", sections.methods.back());
  fleet_guard_sections.klass = &sections.klass;

  // Repair can resolve the navigation singleton before the first target press.
  auto& nav_section = Define("Digit.Prime.Navigation", "NavigationSectionManager", IL2CPP_TYPE_CLASS, &object_class);
  static Il2CppObject            section_instance{&nav_section.klass};
  static FleetMissionNavigation* current_nav = nullptr;
  auto section_get    = +[](const MethodInfo*) { return current_nav ? &section_instance : nullptr; };
  auto manager_get    = +[](Il2CppObject*, const MethodInfo*) { return &warp_navigation; };
  auto controller_get = +[](Il2CppObject*, const MethodInfo*) { return current_nav; };
  AddMethod(nav_section, "get_Instance", reinterpret_cast<void*>(section_get), T(nav_section), {},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddProperty(nav_section, "Instance", nav_section.methods.back());
  AddMethod(nav_section, "get_NavigationManager", reinterpret_cast<void*>(manager_get), T(warp_navigation_class), {});
  AddProperty(nav_section, "NavigationManager", nav_section.methods.back());

  auto& panel  = Define("Digit.Prime.Ships", "FleetLocalViewController", IL2CPP_TYPE_CLASS, &object_class);
  auto& state  = Define("Digit.PrimeServer.Models", "FleetState", IL2CPP_TYPE_VALUETYPE, nullptr, 4);
  auto& action = Define("Digit.PrimeServer.Models", "ActionType", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(ActionType));
  auto& behaviour = Define("Digit.PrimeServer.Models", "ActionBehaviour", IL2CPP_TYPE_VALUETYPE, nullptr, 4);
  state.is_enum = behaviour.is_enum = true;
  const auto& current =
      AddMethod(fleet_data_class, "get_CurrentState", reinterpret_cast<void*>(&FleetNativeState), T(state), {});
  AddProperty(fleet_data_class, "CurrentState", &current);
  AddMethod(panel, "RequestAction", reinterpret_cast<void*>(&FleetNativeRequest), T(bool_class),
            {T(object_class), T(action), T(long_class), T(behaviour), T(object_class)});
  Il2CppObject         object{&panel.klass};
  auto*                owner = reinterpret_cast<FleetLocalViewController*>(&object);
  auto*                fleet = reinterpret_cast<FleetPlayerData*>(&identity_fleet);
  constexpr std::array repairable{FleetState::Docked, FleetState::Destroyed};
  Require(RequestFleetAction(owner, fleet, ActionType::Repair, repairable, FleetState::Repairing)
              && fleet_native_requests == std::vector{ActionBehaviour::Default},
          "successful native repair does not submit an additional help action absent from frozen source");
  fleet_native_requests.clear();
  fleet_native_state = FleetState::Repairing;
  Require(RequestFleetAction(owner, fleet, ActionType::Repair, repairable, FleetState::Repairing)
              && fleet_native_requests == std::vector{ActionBehaviour::AskHelp},
          "already repairing requests alliance help through the original native action");
  fleet_native_requests.clear();
  fleet_native_state = FleetState::IdleInSpace;
  Require(!RequestFleetAction(owner, fleet, ActionType::Repair, repairable, FleetState::Repairing)
              && fleet_native_requests.empty(),
          "repair outside supported fleet states sends no action");
  fleet_native_state          = FleetState::Destroyed;
  fleet_native_default_result = false;
  Require(!RequestFleetAction(owner, fleet, ActionType::Repair, repairable, FleetState::Repairing)
              && fleet_native_requests == std::vector{ActionBehaviour::Default},
          "native rejection remains rejection and does not submit help for a nonrepairing fleet");
  Config::Get().control.queue_enabled = true;
  fleet_native_keys                   = {Action::kToggleQueue};
  recovery_requests.Remember(fleet, {.valid = true, .fleet = 999, .front = 100, .count = 1}, Clock::now());
  const auto roots = warp_roots.size();
  Require(FleetShortcuts() && !Config::Get().control.queue_enabled && fleet_native_saved_section == "control"
              && fleet_native_saved_key == "queue_enabled" && !fleet_native_saved_value
              && warp_roots.size() + 1 == roots,
          "queue shortcut uses registered persistence and retires old recovery identity");
  int        queue_original = 0;
  const auto native_queue   = [&](auto*) {
    ++queue_original;
    return true;
  };
  Require(!ActionQueueManager_IsQueueUnlocked_Hook(native_queue, nullptr) && queue_original == 0,
          "queue disable leaves native unlock uncalled");
  Config::Get().control.queue_enabled = true;
  Require(ActionQueueManager_IsQueueUnlocked_Hook(native_queue, nullptr) && queue_original == 1,
          "queue enable preserves native unlock result");
  Require(!ActionQueueManager_IsQueueUnlocked_Hook([](auto*) { return false; }, nullptr),
          "mod cannot unlock a natively locked queue");
  fleet_native_keys.clear();
  auto& target      = Define("Digit.PrimeServer.Models", "BattleTargetData", IL2CPP_TYPE_CLASS, &object_class);
  auto& viewer_base = Define("Digit.Prime.ObjectViewer", "ObjectViewerBaseWidget", IL2CPP_TYPE_CLASS, &component_class);
  auto& visibility  = Define("Digit.Client.UI", "VisibilityController", IL2CPP_TYPE_CLASS, &object_class);
  auto& viewer      = Define("Digit.Prime.Combat", "PreScanTargetWidget", IL2CPP_TYPE_CLASS, &viewer_base);
  auto& mine        = Define("Digit.Prime.ObjectViewer", "MiningObjectViewerWidget", IL2CPP_TYPE_CLASS, &viewer_base);
  auto& wave   = Define("Digit.Prime.ObjectViewer", "WaveDefenseObjectViewerWidget", IL2CPP_TYPE_CLASS, &viewer_base);
  auto& central =
      Define("Prime.Navigation.ObjectViewer", "WaveDefenseCentralEntityObjectViewerWidget", IL2CPP_TYPE_CLASS, &wave);
  auto& armada = Define("Digit.Prime.ObjectViewer", "ArmadaObjectViewerWidget", IL2CPP_TYPE_CLASS, &viewer_base);
  auto& parent =
      Define("Digit.Prime.ObjectViewer", "ParentObjectViewerViewController", IL2CPP_TYPE_CLASS, &object_class);
  AddMethod(viewer_base, "get_Parent", reinterpret_cast<void*>(&FleetGuardParent), T(parent), {});
  AddProperty(viewer_base, "Parent", viewer_base.methods.back());
  AddMethod(parent, "get_IsShowing", reinterpret_cast<void*>(&FleetMissionActive), T(bool_class), {});
  AddProperty(parent, "IsShowing", parent.methods.back());
  fleet_guard_parent.klass        = &parent.klass;
  auto& scene                     = Define("UnityEngine", "Object[]", IL2CPP_TYPE_SZARRAY, &array_class);
  scene.klass.byval_arg.data.type = T(unity_object_class);
  AddMethod(unity_object_class, "FindObjectsOfType", reinterpret_cast<void*>(&FleetGuardWavesInScene), T(scene),
            {T(type_class)}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  fleet_guard_waves.header.klass = &scene.klass;
  auto& native_behaviour = Define("UnityEngine", "Behaviour", IL2CPP_TYPE_CLASS, &component_class);
  AddMethod(native_behaviour, "get_isActiveAndEnabled", reinterpret_cast<void*>(&FleetMissionActive), T(bool_class),
            {});
  AddProperty(native_behaviour, "isActiveAndEnabled", native_behaviour.methods.back());
  auto& generic_button = Define("Digit.Client.UI", "GenericButtonWidget", IL2CPP_TYPE_CLASS, &native_behaviour);
  auto& popup =
      Define("Digit.Prime.Inventories", "InventoryUsePopupViewController", IL2CPP_TYPE_CLASS, &native_behaviour);
  auto& button_context = Define("Digit.Client.UI", "GenericButtonContext", IL2CPP_TYPE_CLASS, &object_class);
  AddMethod(button_context, "get_Interactable", reinterpret_cast<void*>(&FleetMissionActive), T(bool_class), {});
  AddProperty(button_context, "Interactable", button_context.methods.back());
  AddMethod(generic_button, "get_Context", reinterpret_cast<void*>(&FleetGuardButtonContext), T(button_context), {});
  AddProperty(generic_button, "Context", generic_button.methods.back());
  AddField(wave, "_primaryButton", generic_button, offsetof(FleetGuardPreScan, buttons));
  auto& scan_buttons   = Define("Digit.Prime.Combat", "ScanEngageButtonsWidget", IL2CPP_TYPE_CLASS, &native_behaviour);
  AddField(viewer, "_scanEngageButtonsWidget", scan_buttons, offsetof(FleetGuardPreScan, buttons));
  AddField(viewer, "_addToQueueButtonWidget", generic_button, offsetof(FleetGuardPreScan, queue_button));
  // The pre-scan can have a selected POI before the battle data or Add button loads.
  auto& poi    = Define("Digit.Prime.Navigation", "POI", IL2CPP_TYPE_CLASS, &component_class);
  auto& loader = Define("Digit.Prime.ObjectViewer", "ParentObjectViewerLoadAndShow", IL2CPP_TYPE_CLASS, &object_class);
  AddField(viewer_base, "<CanvasContext>k__BackingField", warp_context_class, offsetof(FleetGuardPreScan, context));
  AddField(warp_context_class, "Poi", poi, offsetof(FleetGuardContextData, poi));
  AddField(warp_context_class, "UserId", string_class, offsetof(FleetGuardContextData, user));
  AddField(viewer, "_battleTargetData", target, offsetof(FleetGuardPreScan, battle));
  AddField(poi, "<ID>k__BackingField", long_class, offsetof(FleetGuardPoi, id));
  AddField(loader, "_activeViewer", viewer_base, offsetof(FleetGuardLoader, viewer));
  AddField(loader, "_activePOI", poi, offsetof(FleetGuardLoader, poi));
  viewer_base.klass.instance_size = viewer.klass.instance_size = sizeof(FleetGuardPreScan);
  warp_context_class.klass.instance_size                       = sizeof(FleetGuardContextData);
  poi.klass.instance_size                                      = sizeof(FleetGuardPoi);
  loader.klass.instance_size                                   = sizeof(FleetGuardLoader);
  AddField(viewer_base, "_visibilityController", visibility, offsetof(FleetNativeViewer, visibility));
  AddField(visibility, "_state", int_class, offsetof(FleetNativeVisibility, state));
  AddMethod(mine, "MineClicked", reinterpret_cast<void*>(&FleetNativeMine), T(void_class), {});
  AddMethod(viewer_base, "HideAllViewers", reinterpret_cast<void*>(&FleetNativeHide), T(void_class), {});
  AddMethod(target, "get_TargetID", reinterpret_cast<void*>(&FleetNativeTarget), T(long_class), {});
  AddMethod(target, "get_IsStarbase", reinterpret_cast<void*>(&FleetGuardStation), T(bool_class), {});
  AddMethod(target, "get_IsOwnStation", reinterpret_cast<void*>(&FleetGuardOwn), T(bool_class), {});
  AddMethod(target, "get_IsValid", reinterpret_cast<void*>(&FleetGuardValid), T(bool_class), {});
  AddMethod(target, "get_TargetUserID", reinterpret_cast<void*>(&FleetGuardUser), T(string_class), {});
  FleetNativeVisibility mine_visibility{{&visibility.klass}}, scan_visibility{{&visibility.klass}};
  FleetNativeViewer     mining_card{{&mine.klass}, &mine_visibility};
  FleetNativeViewer     scan_card{{&viewer.klass}, &scan_visibility};
  fleet_native_widgets[&mine.klass]                     = {&mining_card.header};
  Config::Get().control.primary_requires_visible_target = false;
  fleet_native_widgets[&viewer.klass] = {&scan_card.header};
  Require(TargetViewers::HideFirst() && mine_visibility.state == VisibilityState::Hidden
              && scan_visibility.state == VisibilityState::Visible,
          "first Escape dismissal preserves source viewer-type precedence");
  Require(TargetViewers::HideFirst() && scan_visibility.state == VisibilityState::Hidden,
          "next dismissal reaches the underlying pre-scan instead of closing both layers");
  fleet_native_widgets.clear();

  // Exercise the production dispatcher against selected-slot queue storage and native controls.
  auto& bar          = Define("Digit.Prime.HUD", "FleetBarViewController", IL2CPP_TYPE_CLASS, &object_class);
  auto& manager      = Define("Prime.ActionQueue", "ActionQueueManager", IL2CPP_TYPE_CLASS, &object_class);
  auto& queue_type   = Define("Prime.ActionQueue", "ActionQueueInstance", IL2CPP_TYPE_CLASS, &object_class);
  auto& queue_list   = Define("Fixture", "PrimaryQueueList", IL2CPP_TYPE_CLASS, &object_class);
  auto& queue_vector = Define("Fixture", "PrimaryQueueVector", IL2CPP_TYPE_SZARRAY, &array_class);
  queue_vector.klass.byval_arg.data.type = T(queue_type);
  AddField(bar, "_fleetPanelController", panel, offsetof(FleetGuardBar, panel));
  AddMethod(panel, "CancelButtonClicked", reinterpret_cast<void*>(&FleetGuardCancel), T(void_class), {});
  AddMethod(panel, "get_fleet", reinterpret_cast<void*>(&FleetGuardSelected), T(fleet_data_class), {});
  AddProperty(panel, "fleet", panel.methods.back());
  AddMethod(fleet_data_class, "get_Index", reinterpret_cast<void*>(&FleetGuardIndex), T(int_class), {});
  AddProperty(fleet_data_class, "Index", fleet_data_class.methods.back());
  AddField(queue_type, "<PlayerFleetId>k__BackingField", long_class, offsetof(FleetGuardQueue, fleet));
  AddField(queue_type, "_actionQueue", queue_list, offsetof(FleetGuardQueue, actions));
  AddField(manager, "_battleQueue", queue_vector, offsetof(FleetGuardManager, queues));
  manager.fields.back().type = T(queue_vector);
  AddMethod(queue_list, "get_Count", reinterpret_cast<void*>(&FleetGuardCount), T(int_class), {});
  AddMethod(manager, "get_Instance", reinterpret_cast<void*>(&FleetGuardInstance), T(manager), {},
            METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddProperty(manager, "Instance", manager.methods.back());
  AddMethod(manager, "ClearQueue", reinterpret_cast<void*>(&FleetGuardClear), T(void_class), {T(fleet_data_class)});
  AddMethod(manager, "IsQueueUnlocked", reinterpret_cast<void*>(&FleetGuardUnlocked), T(bool_class), {});
  AddMethod(manager, "IsQueueFull", reinterpret_cast<void*>(&FleetGuardFull), T(bool_class), {T(fleet_data_class)});

  auto& button = Define("UnityEngine.UI", "Button", IL2CPP_TYPE_CLASS, &native_behaviour);
  AddMethod(button, "Press", reinterpret_cast<void*>(&FleetGuardEnqueue), T(void_class), {});
  auto& listener = Define("Digit.Client.UI", "SemaphoreButtonListener", IL2CPP_TYPE_CLASS, &component_class);
  AddField(listener, "_button", button, offsetof(FleetMissionListener, button));
  auto& course = Define("Digit.Prime.Navigation", "SetCourseWidget", IL2CPP_TYPE_CLASS, &native_behaviour);
  AddField(course, "_visibilityController", visibility, offsetof(FleetGuardCourse, visibility));
  AddField(course, "_joinWaveDefenseButton", listener, offsetof(FleetGuardCourse, join));
  auto& mission = Define("Digit.Prime.Navigation", "MissionLocationWidget", IL2CPP_TYPE_CLASS, &native_behaviour);
  auto& navigation =
      Define("Digit.Prime.Navigation", "NavigationInteractionUIViewController", IL2CPP_TYPE_CLASS, &component_class);
  AddField(navigation, "_setCourseWidget", course, offsetof(FleetMissionNavigation, course));
  AddField(navigation, "_missionLocationWidget", mission, offsetof(FleetMissionNavigation, mission));
  AddField(navigation, "_objectViewerLoadAndShow", loader, offsetof(FleetMissionNavigation, loader));
  navigation.klass.instance_size = sizeof(FleetMissionNavigation);
  AddMethod(navigation, "get_CanvasContext", reinterpret_cast<void*>(&FleetGuardCanvas), T(warp_context_class), {});
  AddMethod(navigation, "OnSetCourseButtonClick", reinterpret_cast<void*>(&FleetNormalPress), T(void_class), {});

  FleetGuardList  own_actions{{&queue_list.klass}, 16}, other_actions{{&queue_list.klass}, 16};
  FleetGuardQueue own_queue{{&queue_type.klass}, 999, &own_actions},
      other_queue{{&queue_type.klass}, 1000, &other_actions};
  FleetGuardVector       native_queues{{&queue_vector.klass}, nullptr, 2, {&own_queue, &other_queue}};
  FleetGuardManager      native_manager{{&manager.klass}, &native_queues};
  FleetGuardPanel        native_panel{{&panel.klass}, fleet};
  FleetGuardBar          native_bar{{&bar.klass}, &native_panel};
  FleetNativeVisibility  course_visibility{{&visibility.klass}, VisibilityState::Visible};
  FleetGuardCourse       native_course{{&course.klass}, &course_visibility};
  FleetMissionNavigation native_navigation{
      {&navigation.klass}, nullptr, reinterpret_cast<FleetNativeViewer*>(&native_course)};
  fleet_guard_manager                     = &native_manager;
  fleet_guard_actions                     = &own_actions;
  fleet_native_widgets[&bar.klass]        = {&native_bar.header};
  fleet_native_widgets[&navigation.klass] = {&native_navigation.header};
  fleet_native_state                      = FleetState::IdleInSpace;
  auto& protect_queue                     = Config::Get().control.primary_protects_queue;
  Require(!protect_queue, "primary queue protection remains opt-in by default");
  const auto moves_before = fleet_normal_presses;
  ActOnSelectedFleet({.primary = true});
  Require(fleet_normal_presses == moves_before + 1 && own_actions.reads == 0 && other_actions.reads == 0,
          "disabled protection preserves primary movement without inspecting queues");
  protect_queue = true;
  for (const int32_t count : {1, 16}) {
    own_actions.count = count;
    const auto reads  = own_actions.reads;
    ActOnSelectedFleet({.primary = true});
    Require(fleet_normal_presses == moves_before + 1 && own_actions.reads == reads + 1 && other_actions.reads == 0,
            "one or many selected-fleet targets suppress primary with one count read and no other-slot scan");
  }
  ActOnSelectedFleet({.secondary = true});
  Require(own_actions.reads == 2, "non-primary input performs no queue observation");
  own_actions.count = 0;
  ActOnSelectedFleet({.primary = true});
  Require(fleet_normal_presses == moves_before + 2 && other_actions.reads == 0,
          "another fleet's nonempty queue does not block the empty selected queue");
  own_actions.count           = 16;
  own_queue.fleet             = 1000;
  const auto mismatched_reads = own_actions.reads;
  ActOnSelectedFleet({.primary = true});
  Require(fleet_normal_presses == moves_before + 3 && own_actions.reads == mismatched_reads,
          "a rebound slot with a different owner cannot block the selected fleet");
  own_queue.fleet = 999;
  for (const int32_t count : {-1, 0}) {
    own_actions.count = count;
    ActOnSelectedFleet({.primary = true});
  }
  own_actions.throws = true;
  ActOnSelectedFleet({.primary = true});
  own_actions.throws = false;
  Require(fleet_normal_presses == moves_before + 6, "negative, empty and unavailable counts preserve native primary");
  own_actions.count = 16;
  fleet_guard_index = 2;
  ActOnSelectedFleet({.primary = true});
  fleet_guard_index        = 0;
  fleet_guard_index_throws = true;
  ActOnSelectedFleet({.primary = true});
  fleet_guard_index_throws = false;
  Require(fleet_normal_presses == moves_before + 8, "out-of-range and unavailable selected slots preserve primary");
  const auto clear_reads = own_actions.reads;
  ActOnSelectedFleet({.queue_clear = true});
  Require(fleet_guard_clears == 1 && own_actions.count == 0 && own_actions.reads == clear_reads,
          "explicit queue clearing remains available and does not inspect the queue as primary input");

  // The shared primary/queue chord must still press the native add-to-queue control.
  AddField(generic_button, "_semaphoreButtonListener", listener, offsetof(FleetGuardQueueButton, listener));
  AddMethod(scan_buttons, "get_Context", reinterpret_cast<void*>(&FleetGuardContext), T(target), {});
  AddProperty(scan_buttons, "Context", scan_buttons.methods.back());
  AddMethod(scan_buttons, "get_enabled", reinterpret_cast<void*>(&VisualEnabled), T(bool_class), {});
  AddProperty(scan_buttons, "enabled", scan_buttons.methods.back());
  AddMethod(scan_buttons, "OnEngageButtonClicked", reinterpret_cast<void*>(&FleetGuardEngage), T(void_class), {});
  AddMethod(scan_buttons, "OnScanButtonClicked", reinterpret_cast<void*>(&FleetGuardScan), T(void_class), {});
  auto& deployed    = Define("Digit.PrimeServer.Models", "FleetDeployedData", IL2CPP_TYPE_CLASS, &object_class);
  auto& hull        = Define("Digit.PrimeServer.Models", "HullSpec", IL2CPP_TYPE_CLASS, &object_class);
  auto& hull_type   = Define("Digit.PrimeServer.Models", "HullType", IL2CPP_TYPE_VALUETYPE, nullptr, 4);
  hull_type.is_enum = true;
  AddField(target, "TargetFleetDeployedData", deployed, offsetof(FleetGuardTarget, deployed));
  AddMethod(deployed, "get_Hull", reinterpret_cast<void*>(&FleetGuardHull), T(hull), {});
  AddProperty(deployed, "Hull", deployed.methods.back());
  AddMethod(hull, "get_Type", reinterpret_cast<void*>(&FleetGuardHullType), T(hull_type), {});
  AddProperty(hull, "Type", hull.methods.back());
  Il2CppObject          native_deployed{&deployed.klass}, native_hull{&hull.klass}, native_buttons{&scan_buttons.klass};
  FleetGuardTarget      native_target{{&target.klass}, &native_deployed};
  FleetMissionButton    native_button{{&button.klass}};
  FleetMissionListener  native_listener{{&listener.klass}, &native_button};
  FleetGuardQueueButton native_queue_button{{&generic_button.klass}, &native_listener};
  FleetNativeVisibility target_visibility{{&visibility.klass}, VisibilityState::Visible};
  FleetGuardPreScan     native_scan{{&viewer.klass}, &target_visibility, &native_buttons, &native_queue_button.header};
  fleet_guard_target                  = &native_target;
  fleet_guard_hull                    = &native_hull;
  fleet_native_widgets[&viewer.klass] = {&native_scan.header};
  own_actions.count                   = 16;
  ActOnSelectedFleet({.primary = true, .queue = true, .recall_cancel = true});
  Require(fleet_guard_enqueues == 1 && own_actions.count == 17 && fleet_normal_presses == moves_before + 8,
          "shared primary/queue binding still adds a target without moving or cancelling an idle fleet");
  target_visibility.state = VisibilityState::Visible;
  const auto scan_reads   = own_actions.reads;
  ActOnSelectedFleet({.secondary = true});
  Require(fleet_guard_scans == 1 && own_actions.reads == scan_reads,
          "secondary target scanning remains independent of queue protection");
  protect_queue       = false;
  FleetGuardPoi         native_poi{{&poi.klass}}, other_poi{{&poi.klass}};
  FleetGuardContextData native_context{{&warp_context_class.klass}, &native_poi};
  FleetGuardLoader      native_loader{{&loader.klass}, &native_scan, &native_poi};
  native_scan.context      = &native_context;
  native_navigation.loader = &native_loader;
  Require(QueueTarget(reinterpret_cast<PreScanTargetWidget*>(&native_scan), true).object == &native_poi.header,
          "the active navigation loader owns the pre-scan POI");
  Require(Hub::IsInSystemOrGalaxyOrStarbase() && !Hub::IsInChat(), "the shortcut fixture is in system view");
  selected    = nullptr;
  input_frame = 100;
  unity::Key::Poll();
  Require(!unity::Key::IsInputFocused(), "the map receives shortcuts outside text entry");
  const auto before_replay = warp_roots.size();
  const auto defer         = [&](FleetPress press) {
    target_visibility.state = VisibilityState::Visible;
    fleet_guard_hull        = nullptr;
    ActOnSelectedFleet(press);
    Require(pending_replay && pending_replay->action == (press.queue ? DeferredAction::Add : DeferredAction::Engage)
                && warp_roots.size() == before_replay + 3,
            "one retry owns the fleet, card and target");
    fleet_guard_hull = &native_hull;
  };
  const auto next_frame = [&](int adds, int engages, const char* why) {
    const auto queued = fleet_guard_enqueues, engaged = fleet_guard_engages;
    ++input_frame;
    unity::Key::Poll();
    FleetActionShortcuts();
    fleet_native_keys.clear();
    Require(fleet_guard_enqueues == queued + adds && fleet_guard_engages == engaged + engages && !pending_replay
                && warp_roots.size() == before_replay,
            why);
  };
  constexpr FleetPress shared{.primary = true, .queue = true};
  int                   wave_presses = 0;
  FleetMissionButton    wave_button{{&button.klass}, true, &wave_presses};
  FleetMissionListener  wave_listener{{&listener.klass}, &wave_button};
  Il2CppObject          wave_context{&button_context.klass};
  FleetGuardQueueButton wave_widget{{&generic_button.klass}, &wave_listener, &wave_context};
  FleetNativeVisibility wave_visibility{{&visibility.klass}, VisibilityState::Visible};
  FleetGuardPreScan     wave_card{{&wave.klass}, &wave_visibility, &wave_widget.header, nullptr, &native_context};
  const auto            before_wave = fleet_guard_enqueues;
  for (auto* type : {&wave.klass, &central.klass}) {
    wave_card.header.klass = type;
    native_loader.viewer   = &wave_card;
    const auto prior       = wave_presses;
    ActOnSelectedFleet(shared);
    Require(wave_presses == prior + 1, "fresh Primary uses the selected Wave viewer, including its subclass");
    native_loader.poi = &other_poi;
    ActOnSelectedFleet(shared);
    native_loader.poi = nullptr;
    ActOnSelectedFleet(shared);
    native_loader.poi     = &native_poi;
    visual_dead_object    = &native_poi.header;
    ActOnSelectedFleet(shared);
    visual_dead_object = nullptr;
    Require(wave_presses == prior + 1, "a destroyed Wave target cannot be pressed through a retained reference");
    wave_visibility.state = VisibilityState::Hidden;
    ActOnSelectedFleet(shared);
    wave_visibility.state = VisibilityState::Visible;
    Require(wave_presses == prior + 1 && fleet_guard_enqueues == before_wave && !pending_replay,
            "an unbound, hidden or changing Wave selection cannot redirect the press");
  }
  native_loader.viewer = &native_scan;
  // A freshly created controller may not own the selection yet.
  AddMethod(warp_navigation_class, "get_NavigationInteractionUIViewController", reinterpret_cast<void*>(controller_get),
            T(navigation), {});
  FleetMissionNavigation dormant{{&navigation.klass}};
  fleet_native_widgets[&navigation.klass].push_back(&dormant.header);
  native_loader.viewer = &wave_card;
  ActOnSelectedFleet(shared);
  Require(wave_presses == 2 && fleet_guard_enqueues == before_wave, "ambiguous navigation cannot pick a target");
  current_nav = &native_navigation;
  ActOnSelectedFleet(shared);
  Require(wave_presses == 3 && fleet_guard_enqueues == before_wave, "the active controller wins over a newer one");
  fleet_native_widgets[&navigation.klass].clear();
  ActOnSelectedFleet(shared);
  Require(wave_presses == 4 && fleet_guard_enqueues == before_wave, "the manager can supply an untracked Wave card");
  fleet_native_widgets[&navigation.klass].push_back(&native_navigation.header);
  current_nav              = nullptr;
  native_loader.viewer     = &native_scan;
  fleet_guard_target       = nullptr;
  native_scan.queue_button = nullptr;
  defer({.queue = true});
  native_scan.queue_button = &native_queue_button.header;
  next_frame(1, 0, "Add can wait for its button without a battle context");
  fleet_guard_target = &native_target;
  defer(shared);
  fleet_native_target = -1;
  next_frame(1, 0, "shared Add does not need the battle ID");
  fleet_native_target = 100;
  defer({.primary = true});
  next_frame(0, 1, "Primary retries Engage on its original battle target");
  // Stations have a battle target but no deployed hull, even after the card has finished loading.
  native_target.deployed   = nullptr;
  native_target.station    = true;
  native_scan.queue_button = nullptr;
  native_poi.id            = 0;
  native_target.user       = il2cpp::NewString("station");
  native_context.user      = il2cpp::NewString("station");
  native_scan.battle       = &native_target;
  ActOnSelectedFleet(shared);
  Require(pending_replay && pending_replay->action == DeferredAction::EngageStation
              && warp_roots.size() == before_replay + 4,
          "the shared station press retains both target and selection");
  next_frame(0, 1, "a shared Primary press can engage a player station without an Add button");
  auto replacement_station = native_target;
  native_scan.battle       = &replacement_station;
  ActOnSelectedFleet(shared);
  next_frame(0, 0, "a recycled preview cannot engage through the previous station's buttons");
  native_scan.battle  = &native_target;
  native_context.user = il2cpp::NewString("other");
  ActOnSelectedFleet(shared);
  next_frame(0, 0, "a station press cannot target a different navigation user");
  native_context.user = native_target.user;
  ActOnSelectedFleet(shared);
  native_context.user = il2cpp::NewString("other");
  next_frame(0, 0, "the navigation user must still match at replay");
  native_context.user = native_target.user;
  native_poi.id       = 42;
  ActOnSelectedFleet(shared);
  native_loader.poi = &other_poi;
  next_frame(0, 0, "a station card that is still hiding loses its right to engage");
  native_loader.poi = &native_poi;
  ActOnSelectedFleet(shared);
  native_loader.poi = native_context.poi = &other_poi;
  next_frame(0, 0, "a rebound station selection with the same ID cannot receive the old press");
  native_loader.poi = native_context.poi = &native_poi;
  ActOnSelectedFleet(shared);
  ++native_poi.id;
  next_frame(0, 0, "a reused station POI cannot receive the old press");
  --native_poi.id;
  protect_queue = true;
  ActOnSelectedFleet(shared);
  next_frame(0, 0, "primary protection also covers stations on a shared shortcut");
  protect_queue = false;
  defer({.queue = true});
  next_frame(0, 0, "Queue alone must never attack a station");
  native_target.own = true;
  ActOnSelectedFleet(shared);
  next_frame(0, 0, "the player's own station cannot receive a shared attack");
  native_target.own   = false;
  native_target.valid = false;
  ActOnSelectedFleet(shared);
  next_frame(0, 0, "an invalid station cannot receive a shared attack");
  native_target.valid = true;
  ActOnSelectedFleet(shared);
  native_target.station = false;
  next_frame(0, 0, "reusing the target as a ship cancels the station press");
  native_target.station = true;
  ActOnSelectedFleet(shared);
  ++fleet_native_target;
  next_frame(0, 0, "a changed station ID cancels the press");
  --fleet_native_target;
  native_scan.queue_button = &native_queue_button.header;
  fleet_mission_active     = false;
  ActOnSelectedFleet(shared);
  next_frame(0, 1, "a confirmed station can have a hidden Add button");
  ActOnSelectedFleet(shared);
  fleet_mission_active = true;
  next_frame(0, 0, "the station press cannot redirect when Add becomes available");
  defer(shared);
  next_frame(1, 0, "active Add keeps priority even on a station");
  native_target.station  = false;
  native_target.deployed = &native_deployed;
  defer(shared);
  native_poi.id++;
  next_frame(0, 0, "a reused POI with a new ID invalidates Add even if the battle target stays the same");
  --native_poi.id;
  defer(shared);
  native_loader.poi = native_context.poi = &other_poi;
  next_frame(0, 0, "a different POI with the same ID invalidates Add");
  native_loader.poi = native_context.poi = &native_poi;
  defer(shared);
  native_loader.poi = &other_poi;
  next_frame(0, 0, "a new selection invalidates the old card before it finishes hiding");
  native_loader.poi = &native_poi;
  defer(shared);
  fleet_guard_rebind = &native_poi;
  next_frame(0, 0, "a POI rebound during the queue capacity check cannot receive Add");
  fleet_guard_rebind = nullptr;
  --native_poi.id;
  defer(shared);
  native_scan.queue_button = nullptr;
  next_frame(0, 0, "a missing Add button cannot redirect a shared press to Engage");
  native_scan.queue_button = &native_queue_button.header;
  defer(shared);
  fleet_mission_active = false;
  next_frame(0, 0, "an inactive Add button with a resolved hull cannot redirect to Engage");
  fleet_mission_active = true;
  defer(shared);
  fleet_guard_unlocked = false;
  next_frame(0, 0, "a newly locked queue cannot redirect to Engage");
  fleet_guard_unlocked = true;
  for (auto full : {std::optional{true}, std::optional<bool>{}}) {
    defer(shared);
    fleet_guard_full = full;
    next_frame(0, 0, "a full or unreadable queue consumes Add without an action");
    fleet_guard_full = false;
  }
  defer(shared);
  fleet_guard_type = HullType::ArmadaTarget;
  next_frame(0, 0, "a late armada target cannot turn Add into an attack");
  fleet_guard_type = HullType::Destroyer;
  defer(shared);
  fleet_native_keys         = {Action::kActionView};
  fleet_native_mining_cargo = false;
  next_frame(0, 0, "a fresh cargo shortcut replaces deferred Add");
  fleet_native_mining_cargo.reset();
  defer(shared);
  target_visibility.state = VisibilityState::Hidden;
  next_frame(0, 0, "a hidden pre-scan cannot receive Add");
  defer(shared);
  visual_dead_object = &native_poi.header;
  next_frame(0, 0, "a destroyed POI cannot receive Add");
  visual_dead_object = nullptr;
  defer(shared);
  visual_dead_object = &native_scan.header;
  next_frame(0, 0, "a destroyed pre-scan cannot receive Add");
  visual_dead_object = nullptr;
  defer(shared);
  fleet_native_widgets[&viewer.klass].clear();
  next_frame(0, 0, "a retired pre-scan is not eligible even if it still appears visible");
  fleet_native_widgets[&viewer.klass] = {&native_scan.header};
  defer(shared);
  ++fleet_identity_value;
  next_frame(0, 0, "a rebound fleet cannot receive Add");
  --fleet_identity_value;
  defer(shared);
  auto other_fleet   = identity_fleet;
  native_panel.fleet = reinterpret_cast<FleetPlayerData*>(&other_fleet);
  next_frame(0, 0, "a replacement fleet with the same ID cannot receive Add");
  native_panel.fleet = fleet;
  for (auto press : {shared, FleetPress{.primary = true}}) {
    defer(press);
    scan_visibility.state = VisibilityState::Show;
    fleet_native_widgets[&viewer.klass].push_back(&scan_card.header);
    next_frame(0, 0, "an overlapping pre-scan invalidates the retry");
    fleet_native_widgets[&viewer.klass].pop_back();
    defer(press);
    mine_visibility.state             = VisibilityState::Visible;
    fleet_native_widgets[&mine.klass] = {&mining_card.header};
    next_frame(0, 0, "an overlapping mining card invalidates the retry");
    Require(!fleet_native_mines, "a saved pre-scan press cannot start mining");
    fleet_native_widgets.erase(&mine.klass);
    defer(press);
    native_loader.viewer = &wave_card;
    next_frame(0, 0, "switching the active viewer to Wave Defense consumes a replay");
    Require(wave_presses == 4, "a deferred action never presses the Wave button");
    native_loader.viewer = &native_scan;
    defer(press);
    native_course.join = &native_listener;
    next_frame(0, 0, "a new Wave join control also consumes the retry without joining");
    native_course.join = nullptr;
    defer(press);
    FleetNativeViewer armada_card{{&armada.klass}};
    fleet_native_widgets[&armada.klass] = {&armada_card.header};
    next_frame(0, 0, "an armada card with unknown visibility blocks the retry");
    fleet_native_widgets.erase(&armada.klass);
    defer(press);
    Config::Get().ui.disable_preview_recall = true;
    fleet_native_keys                       = {Action::kActionRecall};
    next_frame(0, 0, "a blocked Recall still supersedes the previous press");
    Config::Get().ui.disable_preview_recall = false;
    defer(press);
    fleet_native_keys = {Action::kActionQueueClear};
    const auto clears = fleet_guard_clears;
    next_frame(0, 0, "a fresh press replaces pending input");
    Require(fleet_guard_clears == clears + 1, "fresh Clear reaches the game exactly once");
  }
  defer({.primary = true});
  ++fleet_native_target;
  next_frame(0, 0, "a battle ID change invalidates Engage even if the POI matches");
  --fleet_native_target;
  defer({.primary = true});
  auto other_target  = native_target;
  fleet_guard_target = &other_target;
  next_frame(0, 0, "a new battle target with the same ID invalidates Engage");
  fleet_guard_target = &native_target;
  defer({.primary = true});
  protect_queue     = true;
  own_actions.count = 1;
  next_frame(0, 0, "primary protection still applies when the queue fills before a deferred Engage");
  defer(shared);
  next_frame(1, 0, "protecting Primary leaves a deferred Add available");
  protect_queue = false;
  defer(shared);
  fleet_native_state = FleetState::WarpCharging;
  fleet_native_keys  = {Action::kActionPrimary, Action::kActionRecallCancel};
  protect_queue      = true;
  next_frame(0, 0, "a fresh shared Cancel Warp press wins over the deferred Add");
  Require(fleet_guard_cancels == 1, "primary protection still allows explicit Cancel Warp");
  protect_queue      = false;
  native_loader.viewer  = &wave_card;
  wave_visibility.state = VisibilityState::Hidden;
  ActOnSelectedFleet({.primary = true, .queue = true, .recall_cancel = true});
  Require(fleet_guard_cancels == 2 && wave_presses == 4 && !pending_replay,
          "a hidden Wave selection cannot swallow an explicit Cancel Warp");
  fleet_native_widgets[&navigation.klass].push_back(&dormant.header);
  const auto before_cancel = fleet_guard_enqueues;
  ActOnSelectedFleet({.primary = true, .queue = true, .recall_cancel = true});
  Require(fleet_guard_cancels == 3 && wave_presses == 4 && fleet_guard_enqueues == before_cancel && !pending_replay,
          "Cancel Warp still works with a hidden Wave card and an extra dormant controller");
  wave_visibility.state = VisibilityState::Visible;
  ActOnSelectedFleet({.primary = true, .queue = true, .recall_cancel = true});
  Require(fleet_guard_cancels == 3 && wave_presses == 4 && fleet_guard_enqueues == before_cancel && !pending_replay,
          "a visible Wave selection with no resolved owner blocks both Cancel Warp and target actions");
  fleet_native_widgets[&navigation.klass].pop_back();
  native_loader.viewer = &native_scan;
  fleet_native_state   = FleetState::IdleInSpace;
  defer(shared);
  ++input_frame;
  next_frame(0, 0, "a late retry expires even when dispatch was skipped");
  defer(shared);
  input_frame += 2;
  RetireFleetReplay();
  Require(!pending_replay && warp_roots.size() == before_replay, "retiring a skipped retry releases the roots");
  fleet_guard_hull   = nullptr;
  const auto engages = fleet_guard_engages;
  const auto expect_no_add = [&] {
    ActOnSelectedFleet({.queue = true});
    Require(!pending_replay && fleet_guard_engages == engages, "a covered pre-scan cannot arm Add");
  };
  FleetNativeViewer covered_armada{{&armada.klass}};
  native_loader.viewer = &wave_card;
  expect_no_add();
  native_loader.viewer     = &native_scan;
  native_course.join       = &native_listener;
  expect_no_add();
  native_course.join                  = nullptr;
  fleet_native_widgets[&armada.klass] = {&covered_armada.header};
  expect_no_add();
  fleet_native_widgets.erase(&armada.klass);
  BindCachedRaycast();
  SetCachedRaycastHit(nullptr, true);
  fleet_native_primary_mouse = true;
  fleet_native_keys          = {Action::kActionPrimary, Action::kActionQueue};
  native_scan.queue_button   = nullptr;
  FleetActionShortcuts();
  Require(!pending_replay && fleet_guard_engages == engages, "unknown pointer ownership cannot arm a shared mouse Add");
  fleet_native_keys.clear();
  fleet_native_primary_mouse = false;
  native_scan.queue_button   = &native_queue_button.header;
  fleet_native_widgets[&viewer.klass].push_back(&scan_card.header);
  ActOnSelectedFleet(shared);
  Require(!pending_replay && fleet_guard_engages == engages, "an ambiguous initial card cannot arm Add");
  fleet_native_widgets[&viewer.klass].pop_back();
  for (auto id : {0, -1}) {
    native_poi.id = id;
    ActOnSelectedFleet(shared);
    Require(!pending_replay && fleet_guard_engages == engages, "an unbound POI cannot defer or fall back to Engage");
  }
  native_poi.id     = 42;
  warp_root_failure = true;
  ActOnSelectedFleet(shared);
  warp_root_failure = false;
  Require(!pending_replay && warp_roots.size() == before_replay, "failed custody cannot leave a deferred action");
  Require(fleet_normal_presses == moves_before + 8, "a deferred action never falls through to travel");
  FleetSpeedupCases(popup, generic_button, button, listener, action, behaviour, native_behaviour, native_panel);
  Require(fleet_guard_scene_queries == 0, "Primary and Queue never search the Unity scene");
  fleet_guard_manager = nullptr;
  fleet_guard_actions = nullptr;
  fleet_guard_target  = nullptr;
  fleet_guard_hull    = nullptr;
  fleet_native_widgets.clear();
  std::cout << "Fleet native actions, queue protection and deferred target checks passed\n";
}
} // namespace

bool InventoryPopupTrackingAvailable()
{ return fleet_popup_tracking; }

namespace base_card
{
bool KeepOpenForRecall(int64_t)
{ return false; }
} // namespace base_card

namespace Shortcut
{
bool IsDown(Action action)
{
  return !fleet_native_capture
         && std::ranges::contains(fleet_native_down_keys ? *fleet_native_down_keys : fleet_native_keys, action);
}
bool IsDown(Action action, TextInputPolicy)
{ return IsDown(action); }
bool IsDownWhen(Action action, bool (*eligible)(unity::KeyCode))
{ return IsDown(action) && eligible(unity::KeyCode::None); }
bool IsDown(Action action, bool allow_mouse)
{
  const bool mouse =
      action == Action::kActionPrimary || action == Action::kActionQueue || action == Action::kActionRepair;
  return IsDown(action) && (allow_mouse || !mouse || !fleet_native_primary_mouse);
}
bool IsPressed(Action action)
{ return !fleet_native_capture && std::ranges::contains(fleet_native_keys, action); }
bool IsDownWithShift(Action action)
{ return IsDown(action); }
bool CaptureBlocksShortcuts() noexcept
{ return fleet_native_capture; }
} // namespace Shortcut

namespace unity::detail
{
std::vector<Il2CppObject*> Instances(Il2CppClass* type)
{
  ++fleet_native_widget_reads[type];
  return fleet_native_widgets[type];
}
Il2CppObject* Newest(Il2CppClass* type)
{
  const auto& values = fleet_native_widgets[type];
  return values.empty() ? nullptr : values.back();
}
Il2CppObject* Only(Il2CppClass* type)
{
  const auto& values = fleet_native_widgets[type];
  return values.size() == 1 ? values.front() : nullptr;
}
} // namespace unity::detail

namespace mining_preview
{
bool Cycle()
{
  ++fleet_native_mining_cycles;
  return fleet_native_mining_cycle;
}
std::optional<bool> AutomaticCargo(RewardsButtonWidget*)
{ return fleet_native_mining_cargo; }
} // namespace mining_preview

namespace runtime_config
{
void SaveSetting(const char* section, const char* key, config_edit::Value value, std::chrono::milliseconds) noexcept
{
  fleet_native_saved_section = section;
  fleet_native_saved_key     = key;
  fleet_native_saved_any     = value;
  ++fleet_native_save_calls;
  if (const auto* boolean = std::get_if<bool>(&value))
    fleet_native_saved_value = *boolean;
}
void RetainSessionIntent(const char* section, const char* key, config_edit::Value value) noexcept
{
  fleet_native_session_section = section;
  fleet_native_session_key     = key;
  fleet_native_session_any     = std::move(value);
  ++fleet_native_session_calls;
}
} // namespace runtime_config
