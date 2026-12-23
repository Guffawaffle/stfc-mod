#pragma once

// Actual cached-hit binding and pointer admission for chat, station and Haven orbit, and fleet actions.
// Native raycast/parent bodies and action consumers are controlled.
namespace
{
struct ChatPointerHit {
  Il2CppObject       header;
  unity::GameObject* object = nullptr;
};
struct ChatPointerWaveCourse {
  Il2CppObject header;
  FleetNativeVisibility* visibility = nullptr;
  FleetMissionListener* join = nullptr;
};
Il2CppObject                                      chat_pointer_list{}, chat_pointer_count_box{}, chat_pointer_rewards{};
ChatPointerHit                                    chat_pointer_hit{};
Il2CppObject                                      chat_pointer_messages{}, chat_pointer_preview{}, chat_pointer_full{};
Il2CppObject                                      station_pointer_badge{}, station_pointer_icon{};
unity::GameObject                                 chat_pointer_object{};
std::vector<unity::GameObject*>                   chat_pointer_hits;
std::map<const Il2CppType*, Il2CppReflectionType> chat_pointer_types;
const MethodInfo *chat_pointer_raycast = nullptr, *chat_pointer_count = nullptr, *chat_pointer_item = nullptr;
int32_t           chat_pointer_size  = 0;
int               chat_pointer_owner = 0, chat_pointer_queries = 0, chat_pointer_primary_calls = 0;
bool chat_pointer_query_throws = false, chat_pointer_parent_throws = false, chat_pointer_count_throws = false;

Il2CppObject* ChatPointerType(const Il2CppType* type)
{
  auto& reflection        = chat_pointer_types[type];
  reflection.object.klass = &type_class.klass;
  reflection.type         = type;
  return &reflection.object;
}
unity::Component* ChatPointerParent(unity::GameObject* object, Il2CppReflectionType* type, bool inactive,
                                    const MethodInfo*)
{
  Require(!inactive && HavenFixtureRooted(object), "only the rooted top hit's active parent hierarchy is queried");
  if (chat_pointer_parent_throws)
    throw Il2CppExceptionWrapper(&thrown);
  auto* wanted = il2cpp_class_from_type(type->type);
  const std::array<Il2CppObject*, 6> owners{nullptr,
                                            &chat_pointer_messages,
                                            &chat_pointer_preview,
                                            &chat_pointer_full,
                                            &station_pointer_badge,
                                            &station_pointer_icon};
  auto*                              owner = owners.at(static_cast<size_t>(chat_pointer_owner));
  return object == &chat_pointer_object && owner && owner->klass == wanted ? reinterpret_cast<unity::Component*>(owner)
                                                                           : nullptr;
}
Il2CppObject* ChatPointerInvoke(const MethodInfo* method, void* receiver, void** args, Il2CppException** exception,
                                bool& handled)
{
  handled = method == chat_pointer_raycast || method == chat_pointer_count || method == chat_pointer_item;
  if (!handled)
    return nullptr;
  if ((method == chat_pointer_raycast && chat_pointer_query_throws)
      || (method == chat_pointer_count && chat_pointer_count_throws)) {
    *exception = &thrown;
    return nullptr;
  }
  if (method == chat_pointer_raycast) {
    ++chat_pointer_queries;
    Require(!receiver && args[0] == &event_system && HavenFixtureRooted(&event_system),
            "cached raycast uses the rooted current EventSystem");
    return &chat_pointer_list;
  }
  Require(receiver == &chat_pointer_list && HavenFixtureRooted(receiver), "raycast result list stays rooted");
  if (method == chat_pointer_count) {
    chat_pointer_size = static_cast<int32_t>(chat_pointer_hits.size());
    return &chat_pointer_count_box;
  }
  Require(*static_cast<int32_t*>(args[0]) == 0, "only the first sorted hit may own the click");
  chat_pointer_hit.object = chat_pointer_hits.front();
  return &chat_pointer_hit.header;
}
bool ChatPointerRewardActive(Il2CppObject*, const MethodInfo*)
{ return true; }
void ChatPointerRewardPrimary(Il2CppObject*, const MethodInfo*)
{ ++chat_pointer_primary_calls; }

void OrbitOverlayPointerCases(FakeClass& hub, FakeClass& vector2)
{
  auto& badge = Define("Prime.Starbase.Scripts.UI", "StationFloatyDetailsWidget", IL2CPP_TYPE_CLASS, &component_class);
  auto& icon  = Define("Digit.Prime.Starbase", "ModuleIconWidget", IL2CPP_TYPE_CLASS, &component_class);
  station_pointer_badge.klass = &badge.klass;
  station_pointer_icon.klass  = &icon.klass;
  SetUpStationCameraInput(hub);
  SetUpHavenPlacement();
  auto& input_module   = Define("UnityEngine.EventSystems", "BaseInputModule", IL2CPP_TYPE_CLASS, &component_class);
  auto& pointer_module = Define("UnityEngine.EventSystems", "PointerInputModule", IL2CPP_TYPE_CLASS, &input_module);
  auto& event_data     = Define("UnityEngine.EventSystems", "PointerEventData", IL2CPP_TYPE_CLASS, &object_class);
  static Il2CppObject       module{}, event{};
  static unity::GameObject* recorded_hit = nullptr;
  module.klass                           = &pointer_module.klass;
  event.klass                            = &event_data.klass;
  auto* active_module                    = +[](Il2CppObject*, const MethodInfo*) { return &module; };
  AddMethod(event_system_class, "get_currentInputModule", reinterpret_cast<void*>(active_module), T(input_module), {});
  auto* last_event = +[](Il2CppObject* receiver, int32_t pointer, const MethodInfo*) {
    Require(HavenFixtureRooted(receiver) && pointer == -1, "recorded hit uses the rooted mouse input module");
    return &event;
  };
  AddMethod(pointer_module, "GetLastPointerEventData", reinterpret_cast<void*>(last_event), T(event_data),
            {T(int_class)});
  auto* entered = +[](Il2CppObject* receiver, const MethodInfo*) {
    Require(HavenFixtureRooted(receiver), "recorded pointer event remains rooted");
    return recorded_hit;
  };
  AddMethod(event_data, "get_pointerEnter", reinterpret_cast<void*>(entered), T(game_object_class), {});
  static unity::Vector2 wheel{}, position{};
  auto* read_wheel = +[](Il2CppObject*, const MethodInfo*) { return wheel; };
  auto* read_point = +[](Il2CppObject*, const MethodInfo*) { return position; };
  AddMethod(event_data, "get_scrollDelta", reinterpret_cast<void*>(read_wheel), T(vector2), {});
  AddMethod(event_data, "get_position", reinterpret_cast<void*>(read_point), T(vector2), {});
  using haven_orbit_binding::OrbitPressAllowed;
  using enum unity::KeyCode;
  const auto reset_view = [] {
    StationCameraState state{};
    state.view                     = {30, 15};
    haven_fixture_shortcuts::reset = true;
    ++input_frame;
    StationCameraInput(state, {0, 0, 0, 1});
    haven_fixture_shortcuts::reset = false;
    return !state.view.Active();
  };
  haven_fixture_ui  = true;
  chat_pointer_hits = {&chat_pointer_object};
  for (int owner : {4, 5}) {
    chat_pointer_owner = owner;
    Require(OrbitPressAllowed(Mouse2) && !OrbitPressAllowed(Mouse0) && !OrbitPressAllowed(Space),
            "only the matching middle-button shortcut starts over a station floaty");
    Require(reset_view(), "middle-button reset clears the station view over either floaty");
  }
  chat_pointer_owner = 4;
  chat_pointer_hits.clear();
  recorded_hit = &chat_pointer_object;
  const auto scroll_target = [] {
    auto hit = scroll_input::ScrollTarget();
    Require(hit.succeeded, "scroll target lookup succeeded");
    return hit.value.Get<unity::GameObject>();
  };
  position = {camera_mouse.x, camera_mouse.y};
  Require(!scroll_target(), "hover alone is not a wheel event");
  wheel.y = -0.25f;
  Require(scroll_target() == recorded_hit, "an empty raycast can recover the current fractional wheel target");
  position.x += 1;
  Require(!scroll_target(), "a stale mouse position cannot steal a map scroll");
  position.x -= 1;
  chat_pointer_hits = {&selected_object};
  Require(scroll_target() == &selected_object, "a foreground hit wins over the recorded scroll target");
  chat_pointer_hits.clear();
  wheel = {};
  Require(OrbitPressAllowed(Mouse2) && reset_view() && !OrbitPressAllowed(Mouse0),
          "the recorded level badge admits the middle-button actions when the current raycast is empty");
  StationCameraState station_view{};
  haven_fixture_shortcuts::held = haven_fixture_shortcuts::down = true;
  StationCameraInput(station_view, {0, 0, 0, 1});
  Require(station_view.dragging, "Station Interior starts orbit over a recorded level badge");
  haven_fixture_shortcuts::down          = false;
  haven_fixture_shortcuts::drag_held_key = Mouse0;
  camera_mouse.x += 100;
  StationCameraInput(station_view, {0, 0, 0, 1});
  Require(!station_view.dragging && !station_view.view.Active(),
          "a held left-button alternative cannot take over a Station badge drag");
  haven_fixture_shortcuts::drag_held_key = Mouse2;
  haven_fixture_shortcuts::down          = true;
  haven_fixture_ui                       = false;
  StationCameraInput(station_view, {0, 0, 0, 1});
  Require(station_view.dragging, "Station Interior starts a clear-scene drag");
  station_view.view              = {30, 15};
  haven_fixture_ui               = true;
  chat_pointer_hits              = {&selected_object};
  haven_fixture_shortcuts::down  = false;
  haven_fixture_shortcuts::reset = true;
  camera_mouse.x += 100;
  StationCameraInput(station_view, {0, 0, 0, 1});
  Require(!station_view.dragging && station_view.view.yaw == 30 && station_view.view.tilt == 15,
          "a reset rejected by Station UI ends the drag and keeps the current view");
  haven_fixture_shortcuts::reset = false;
  chat_pointer_hits.clear();
  HavenOrbitState haven_view{};
  haven_fixture_shortcuts::held = haven_fixture_shortcuts::down = true;
  for (int owner : {4, 5}) {
    chat_pointer_owner = owner;
    UpdateHavenOrbitInput(haven_view, 45);
    Require(haven_view.dragging, "Haven orbit starts over either shared widget using the recorded mouse hit");
    haven_fixture_shortcuts::down          = false;
    haven_fixture_shortcuts::drag_held_key = Mouse0;
    camera_mouse.x += 100;
    UpdateHavenOrbitInput(haven_view, 45);
    Require(!haven_view.dragging && haven_view.yaw == 0,
            "a held left-button alternative cannot take over a Haven badge drag");
    haven_fixture_shortcuts::drag_held_key = Mouse2;
    haven_fixture_shortcuts::down          = true;
    haven_fixture_shortcuts::reset = true;
    haven_view.yaw                 = 30;
    haven_view.tilt                = 15;
    UpdateHavenOrbitInput(haven_view, 45);
    Require(haven_view.yaw == 0 && haven_view.tilt == 0 && !haven_view.dragging,
            "Haven reset over either shared widget wins over a pending drag");
    haven_fixture_shortcuts::reset = false;
  }
  haven_fixture_placement = true;
  UpdateHavenOrbitInput(haven_view, 45);
  Require(!haven_view.dragging, "a qualified Haven badge cannot start orbit during placement");
  haven_view.yaw                 = 30;
  haven_fixture_shortcuts::reset = true;
  UpdateHavenOrbitInput(haven_view, 45);
  Require(haven_view.yaw == 30 && !haven_view.dragging, "placement also blocks Haven reset over a badge");
  haven_fixture_placement = false;
  recorded_hit            = &selected_object;
  UpdateHavenOrbitInput(haven_view, 45);
  Require(haven_view.yaw == 30 && !haven_view.dragging, "an unrelated recorded hit blocks Haven reset");
  haven_fixture_shortcuts::reset = haven_fixture_shortcuts::held = haven_fixture_shortcuts::down = false;
  Require(!OrbitPressAllowed(Mouse2) && !reset_view(), "an unrelated recorded target blocks both actions");
  recorded_hit      = &chat_pointer_object;
  chat_pointer_hits = {&selected_object, &chat_pointer_object};
  Require(!OrbitPressAllowed(Mouse2) && !reset_view(),
          "a station floaty beneath another UI hit cannot admit orbit or reset");
  chat_pointer_hits = {&chat_pointer_object};
  for (bool* failure : {&chat_pointer_query_throws, &chat_pointer_count_throws, &chat_pointer_parent_throws}) {
    *failure = true;
    Require(!OrbitPressAllowed(Mouse2) && warp_roots.empty(),
            "an unknown UI hit or ancestry blocks the drag and releases all roots");
    *failure = false;
  }
  recorded_hit     = nullptr;
  has_event_system = false;
  Require(!OrbitPressAllowed(Mouse2), "an unavailable pointer observation cannot start orbit");
  has_event_system = true;
  haven_fixture_ui = false;
  chat_pointer_hits.clear();
  Require(OrbitPressAllowed(Mouse0), "other configured bindings can still start in the clear scene");
}

FakeClass& BindCachedRaycast()
{
  auto& vector2  = Define("UnityEngine", "Vector2", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(unity::Vector2));
  auto& raycasts = Define("Digit.Client.UI", "RaycastExtensions", IL2CPP_TYPE_CLASS, &object_class);
  auto& raycast  = Define("UnityEngine.EventSystems", "RaycastResult", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(void*));
  auto& list     = Define("PointerFixture", "RaycastList", IL2CPP_TYPE_CLASS, &object_class);
  raycast.klass.instance_size = sizeof(ChatPointerHit);
  AddField(raycast, "m_GameObject", game_object_class, offsetof(ChatPointerHit, object));
  auto& query = AddMethod(raycasts, "CachedRaycast", reinterpret_cast<void*>(&Never), T(list),
                          {T(event_system_class), T(vector2)}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  auto& count = AddMethod(list, "get_Count", reinterpret_cast<void*>(&Never), T(int_class), {});
  auto& item  = AddMethod(list, "get_Item", reinterpret_cast<void*>(&Never), T(raycast), {T(int_class)});
  for (auto* method : {&query, &count, &item})
    method->invoker_method = &WarpInvokerSentinel;
  chat_pointer_raycast          = &query;
  chat_pointer_count            = &count;
  chat_pointer_item             = &item;
  chat_pointer_list.klass       = &list.klass;
  chat_pointer_count_box.klass  = &int_class.klass;
  chat_pointer_hit.header.klass = &raycast.klass;
  extra_value_box               = &chat_pointer_count_box;
  extra_value_payload           = &chat_pointer_size;
  tow_runtime_invoke_override   = &ChatPointerInvoke;
  type_object_override          = &ChatPointerType;
  return vector2;
}

void SetCachedRaycastHit(unity::GameObject* hit, bool failed)
{
  chat_pointer_query_throws = failed;
  chat_pointer_hits.clear();
  if (hit)
    chat_pointer_hits.push_back(hit);
}

void ChatPointerCases()
{
  // Full fleet dispatch requires a live navigation section, even when a rewards-screen shortcut does not.
  auto& hub = Define("Digit.Client.Core", "Hub", IL2CPP_TYPE_CLASS, &object_class);
  auto& sections = Define("Digit.Client.Sections", "SectionManager", IL2CPP_TYPE_CLASS, &object_class);
  auto& get_sections = AddMethod(hub, "get_SectionManager", reinterpret_cast<void*>(&CameraNativeSections), T(sections),
                                 {}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddProperty(hub, "SectionManager", &get_sections);
  auto& get_section = AddMethod(sections, "get_CurrentSection", reinterpret_cast<void*>(&CameraNativeSection),
                                T(int_class), {});
  AddProperty(sections, "CurrentSection", &get_section);
  camera_native_sections.klass = &sections.klass;
  camera_native_section = SectionID::Navigation_System;
  auto& vector2 = BindCachedRaycast();
  AddMethod(game_object_class, "GetComponentInParent", reinterpret_cast<void*>(&ChatPointerParent), T(component_class),
            {T(type_class), T(bool_class)});
  auto& messages =
      Define("Digit.Prime.Chat", "ChatMessageListLocalViewController", IL2CPP_TYPE_CLASS, &component_class);
  auto& preview = Define("Digit.Prime.Chat", "ChatPreviewController", IL2CPP_TYPE_CLASS, &component_class);
  auto& full    = Define("Digit.Prime.Chat", "FullScreenChatViewController", IL2CPP_TYPE_CLASS, &component_class);
  chat_pointer_messages.klass   = &messages.klass;
  chat_pointer_preview.klass    = &preview.klass;
  chat_pointer_full.klass       = &full.klass;
  chat_pointer_object.klass     = &game_object_class.klass;
  auto& rewards =
      Define("Digit.Prime.Missions.UI", "AnimatedRewardsScreenViewController", IL2CPP_TYPE_CLASS, &object_class);
  AddMethod(rewards, "IsActive", reinterpret_cast<void*>(&ChatPointerRewardActive), T(bool_class), {});
  AddMethod(rewards, "GoBackToLastSection", reinterpret_cast<void*>(&ChatPointerRewardPrimary), T(void_class), {});
  chat_pointer_rewards.klass           = &rewards.klass;
  fleet_native_widgets[&rewards.klass] = {&chat_pointer_rewards};
  selected                             = nullptr;
  has_event_system                     = true;
  ++input_frame;
  unity::Key::Poll();
  fleet_native_keys          = {Action::kActionPrimary};
  fleet_native_primary_mouse = true;
  chat_pointer_hits          = {&chat_pointer_object};
  for (int owner : {1, 2, 3}) {
    chat_pointer_owner = owner;
    const auto before  = chat_pointer_primary_calls;
    Require(!FleetActionShortcuts() && chat_pointer_primary_calls == before && warp_roots.empty(),
            "chat row, preview and full view own mouse primary without consuming native Update");
  }
  chat_pointer_owner         = 1;
  const auto queries         = chat_pointer_queries;
  fleet_native_primary_mouse = false;
  Require(FleetActionShortcuts() && chat_pointer_primary_calls == 1 && chat_pointer_queries == queries,
          "keyboard primary remains independent of pointer position and needs no raycast");
  fleet_native_primary_mouse = true;
  chat_pointer_hits.clear();
  Require(FleetActionShortcuts() && chat_pointer_primary_calls == 2, "empty world retains mouse primary");
  // Chat underneath an unrelated UI hit cannot claim its pointer.
  chat_pointer_hits = {&selected_object, &chat_pointer_object};
  Require(FleetActionShortcuts() && chat_pointer_primary_calls == 3, "occluded chat never steals another top hit");
  chat_pointer_hits = {&chat_pointer_object};
  for (bool* failure : {&chat_pointer_query_throws, &chat_pointer_count_throws, &chat_pointer_parent_throws}) {
    *failure = true;
    Require(!FleetActionShortcuts() && chat_pointer_primary_calls == 3 && warp_roots.empty(),
            "unavailable ownership cannot authorize mouse primary or leak roots");
    *failure = false;
  }
  warp_root_failure = true;
  Require(!FleetActionShortcuts() && chat_pointer_primary_calls == 3, "failed custody reserves mouse primary");
  warp_root_failure = false;
  chat_pointer_hits.clear();
  Require(FleetActionShortcuts() && chat_pointer_primary_calls == 4 && warp_roots.empty(),
          "next known world hit recovers ordinary primary dispatch");

  // The default SPACE|MOUSE1 recall-cancel binding keeps FleetPress::Any true after mouse primary is filtered.
  // Exercise the real Wave action with its native course button visible, rather than just the rewards shortcut.
  fleet_native_widgets.erase(&rewards.klass);
  auto& behaviour = Define("UnityEngine", "Behaviour", IL2CPP_TYPE_CLASS, &component_class);
  const auto& active = AddMethod(behaviour, "get_isActiveAndEnabled",
                                reinterpret_cast<void*>(&FleetMissionActive), T(bool_class), {});
  AddProperty(behaviour, "isActiveAndEnabled", &active);
  auto& button = Define("UnityEngine.UI", "Button", IL2CPP_TYPE_CLASS, &behaviour);
  AddMethod(button, "Press", reinterpret_cast<void*>(&FleetMissionPress), T(void_class), {});
  auto& listener = Define("Digit.Client.UI", "SemaphoreButtonListener", IL2CPP_TYPE_CLASS, &component_class);
  AddField(listener, "_button", button, offsetof(FleetMissionListener, button));
  auto& visibility = Define("Digit.Client.UI", "VisibilityController", IL2CPP_TYPE_CLASS, &object_class);
  AddField(visibility, "_state", int_class, offsetof(FleetNativeVisibility, state));
  auto& course = Define("Digit.Prime.Navigation", "SetCourseWidget", IL2CPP_TYPE_CLASS, &behaviour);
  AddField(course, "_visibilityController", visibility, offsetof(ChatPointerWaveCourse, visibility));
  AddField(course, "_joinWaveDefenseButton", listener, offsetof(ChatPointerWaveCourse, join));
  auto& navigation = Define("Digit.Prime.Navigation", "NavigationInteractionUIViewController",
                            IL2CPP_TYPE_CLASS, &component_class);
  AddField(navigation, "_setCourseWidget", course, offsetof(FleetMissionNavigation, course));
  FleetMissionButton native_button{{&button.klass}};
  FleetMissionListener native_listener{{&listener.klass}, &native_button};
  FleetNativeVisibility native_visibility{{&visibility.klass}, VisibilityState::Visible};
  ChatPointerWaveCourse native_course{{&course.klass}, &native_visibility, &native_listener};
  FleetMissionNavigation native_navigation{{&navigation.klass}, nullptr,
                                            reinterpret_cast<FleetNativeViewer*>(&native_course)};
  fleet_native_widgets[&navigation.klass] = {&native_navigation.header};
  fleet_native_keys = {Action::kActionPrimary, Action::kActionRecallCancel};
  fleet_native_primary_mouse = true;
  chat_pointer_hits = {&chat_pointer_object};
  for (const auto owner : {1, 2, 3}) {
    chat_pointer_owner = owner;
    Require(!FleetActionShortcuts() && fleet_mission_presses == 0,
            "chat-owned default left click cannot join a visible wave through recall-cancel admission");
  }
  chat_pointer_query_throws = true;
  Require(!FleetActionShortcuts() && fleet_mission_presses == 0,
          "unknown mouse ownership cannot join a wave through another admitted action");
  chat_pointer_query_throws = false;
  fleet_native_primary_mouse = false;
  Require(!FleetActionShortcuts() && fleet_mission_presses == 1,
          "keyboard primary still joins the wave through its native button");
  OrbitOverlayPointerCases(hub, vector2);
  fleet_native_keys.clear();
  fleet_native_primary_mouse = false;
  fleet_native_widgets.clear();
  tow_runtime_invoke_override = nullptr;
  type_object_override        = nullptr;
  extra_value_box             = nullptr;
  extra_value_payload         = nullptr;
  std::cout << "Chat, station and Haven pointer routing: first hit, recorded mouse hit and input guards passed\n";
}
} // namespace
