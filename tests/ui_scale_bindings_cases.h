#pragma once

// Production scaling callbacks and setting mutations. The existing controlled
// runtime supplies metadata, tracking snapshots and the setting-writer sink.
// DPI/cursor calls are replaced here; this does not qualify a real display.
#include <spdlog/sinks/callback_sink.h>
#include <unity/tracker.h>
#if _WIN32
#include <Windows.h>
#endif

namespace
{
float ui_scale_fixture_dpi           = 1.0f;
int   ui_scale_fixture_dpi_reads     = 0;
int   ui_scale_fixture_dpi_refreshes = 0, ui_scale_fixture_cursor_sets = 0;
bool  ui_scale_selector_tracking = true;
int   ui_scale_selector_scans    = 0;
float UiScaleFixtureDpi(bool refresh = false)
{
  ++ui_scale_fixture_dpi_reads;
  ui_scale_fixture_dpi_refreshes += refresh;
  return ui_scale_fixture_dpi;
}
#if _WIN32
HCURSOR UiScaleFixtureLoadCursor(HINSTANCE, LPCTSTR)
{ return reinterpret_cast<HCURSOR>(uintptr_t{1}); }
HCURSOR UiScaleFixtureSetCursor(HCURSOR)
{
  ++ui_scale_fixture_cursor_sets;
  return nullptr;
}
#endif
} // namespace

bool FleetMeshSelectorTrackingAvailable()
{ return ui_scale_selector_tracking; }

// The top-level shortcut fixture already defines these exports as sinks.
// Compile this feature's actual definitions under private fixture names.
#define AdjustUiScale UiScaleConsumerAdjust
#define CurrentUiScaleContext UiScaleConsumerContext
#define AdjustUiShipScale UiScaleConsumerAdjustShip
#define AdjustUiShipIconScale UiScaleConsumerAdjustShipIcon
#define SetUiShipScale UiScaleConsumerSetShip
#define WindowDpiScale UiScaleFixtureDpi
#if _WIN32
#pragma push_macro("LoadCursor")
#pragma push_macro("SetCursor")
#undef LoadCursor
#define LoadCursor UiScaleFixtureLoadCursor
#define SetCursor UiScaleFixtureSetCursor
#endif
#include "../src/mod/features/ui_scale.cc"
#if _WIN32
#pragma pop_macro("SetCursor")
#pragma pop_macro("LoadCursor")
#endif
#undef WindowDpiScale
#undef SetUiShipScale
#undef AdjustUiShipScale
#undef AdjustUiShipIconScale
#undef AdjustUiScale
#undef CurrentUiScaleContext

namespace
{
struct UiScaleTransformObject {
  Il2CppObject   header;
  unity::Vector3 scale{2, 3, 4};
  int            writes    = 0;
  bool           fail_read = false;
};
struct UiScaleGameObject {
  Il2CppObject         header;
  unity::Transform*    transform = nullptr;
  il2cpp::ArrayObject* scrollers = nullptr;
  unity::Canvas*       canvas    = nullptr;
  Il2CppString*        name      = nullptr;
};
struct UiScalePipObject {
  Il2CppObject       header;
  unity::GameObject* object;
};
struct UiScaleSelectorObject {
  Il2CppObject       header;
  unity::GameObject* object = nullptr;
  FleetPipMesh*      pip    = nullptr;
  unity::GameObject* owner  = nullptr;
};
struct UiScaleScreenObject {
  Il2CppObject         header;
  unity::CanvasScaler* scaler = nullptr;
  UIFrameManager*      frames = nullptr;
};
struct UiScaleCanvasObject {
  Il2CppObject       header;
  Il2CppString*      name              = nullptr;
  unity::Transform*  transform         = nullptr;
  bool               visible           = true;
  unity::GameObject* object            = nullptr;
  bool               in_transition     = false;
  VisibilityState    state             = VisibilityState::Visible;
  bool               requested_visible = true;
  il2cpp::Object*    context           = nullptr;
  int32_t            instance_id       = visual_id;
  bool               exclusive         = false;
  bool               active            = true;
  bool               fail_active       = false;
  float              minimum_width     = 120.0f;
  float              preferred_width   = 850.0f;
};
struct UiScaleNavigationOverlayObject {
  Il2CppObject      header;
  CanvasController* controller = nullptr;
};
struct UiScaleFleetLabelWidget {
  Il2CppObject            header;
  FleetDeployedData*      fleet         = nullptr;
  unity::GameObject*      inner         = nullptr;
  unity::TextMeshProUGUI* name          = nullptr;
  unity::TextMeshProUGUI* level         = nullptr;
  bool                    fail_context  = false;
  int                     context_reads = 0;
};
struct UiScaleRectObject {
  UiScaleTransformObject transform;
  unity::Transform*      parent = nullptr;
  unity::Vector2         delta{}, anchor_min{}, anchor_max{1, 1};
  unity::Rect            bounds{0, 0, 1600, 900};
  int                    delta_writes   = 0;
  bool                   dynamic_rect   = false;
  float*                 applied_factor = nullptr;
  unity::Vector2         position{};
  unity::GameObject*     object = nullptr;
};
struct UiScaleDockResizerObject {
  Il2CppObject   header;
  unity::Vector2 desired{};
  bool           dragging = false;
};
struct UiScaleDockManagerObject {
  Il2CppObject          header;
  UIFrameComponent*     side;
  UIFrameResizeHandler* resizer;
  unity::RectTransform* root;
  UiScaleRectObject*    main;
  UIFrameComponent*     main_frame = nullptr;
  int                   writes = 0;
};
struct UiScaleScalerObject {
  Il2CppObject       header;
  unity::Canvas*     canvas           = nullptr;
  unity::GameObject* object           = nullptr;
  float              factor           = 0.75f;
  float              applied_factor   = 0.75f;
  int                writes           = 0;
  int                immediate_writes = 0;
  bool               fail_apply       = false;
  bool               skip_apply       = false;
};
struct UiScaleRootCanvasObject {
  Il2CppObject header;
  float*       applied_factor;
};
struct UiScaleScrollerObject {
  Il2CppObject          header;
  bool                  initialized = true, ready = true, regenerating = false;
  Il2CppObject *        spawning = nullptr, *initializing = nullptr;
  unity::RectTransform *viewport = nullptr, *content = nullptr;
  float                 screen_width = 1425, screen_height = 1109;
  int                   notifications = 0, current_index = 0, first_row = 0, position_reads = 0;
  CanvasController*     canvas = nullptr;
};
struct UiScaleScrollerArray {
  Il2CppObject        header;
  Il2CppArrayBounds*  bounds = nullptr;
  il2cpp_array_size_t length = 1;
  Il2CppObject*       values[3]{};
};
UiScaleScrollerArray               ui_scale_selectors;
il2cpp::Array<FleetMeshSelector*>* UiScaleFindSelectors(Il2CppReflectionType*, const MethodInfo*)
{
  ++ui_scale_selector_scans;
  return reinterpret_cast<il2cpp::Array<FleetMeshSelector*>*>(&ui_scale_selectors);
}
struct UiScaleVector2Box {
  Il2CppObject   header;
  unity::Vector2 value{};
} ui_scale_position_box;
const MethodInfo *               ui_scale_normalized_method = nullptr, *ui_scale_notify_method = nullptr;
int                              ui_scale_scroller_scans = 0, ui_scale_position_reads = 0;
Il2CppObject                     ui_scale_sections{};
int                              ui_scale_section_reads = 0;
Il2CppObject                     ui_scale_navigation_sections{};
int                              ui_scale_navigation_reads  = 0;
int                              ui_scale_canvas_name_reads = 0;
int                              ui_scale_hierarchy_reads   = 0;
UiScaleNavigationOverlayObject   ui_scale_entity_overlay{};
SectionID                        ui_scale_section          = SectionID::Navigation_System;
bool                             ui_scale_section_changing = false;
std::array<CanvasController*, 7> ui_scale_foreground{};
std::vector<int32_t>             ui_scale_foreground_queries;
int32_t                          ui_scale_foreground_failure = -1;

Il2CppObject* UiScaleSections(const MethodInfo*)
{
  ++ui_scale_section_reads;
  return &ui_scale_sections;
}
Il2CppObject* UiScaleNavigationSections(const MethodInfo*)
{
  ++ui_scale_navigation_reads;
  return &ui_scale_navigation_sections;
}
NavigationManager* UiScaleNavigationManager(Il2CppObject*, const MethodInfo*)
{ return reinterpret_cast<NavigationManager*>(&warp_navigation); }
NavigationOverlayCanvas* UiScaleEntityOverlay(Il2CppObject*, const MethodInfo*)
{
  return ui_scale_entity_overlay.controller ? reinterpret_cast<NavigationOverlayCanvas*>(&ui_scale_entity_overlay)
                                            : nullptr;
}
CanvasController* UiScaleEntityController(UiScaleNavigationOverlayObject* overlay, const MethodInfo*)
{ return overlay->controller; }
FleetDeployedData* UiScaleFleetContext(UiScaleFleetLabelWidget* widget, const MethodInfo*)
{
  ++widget->context_reads;
  if (widget->fail_context)
    throw Il2CppExceptionWrapper(&thrown);
  return widget->fleet;
}
SectionID UiScaleSection(Il2CppObject*, const MethodInfo*)
{ return ui_scale_section; }
bool UiScaleSectionChanging(Il2CppObject*, const MethodInfo*)
{ return ui_scale_section_changing; }
CanvasController* UiScaleForeground(int32_t priority, bool visible_only, const MethodInfo*)
{
  Require(visible_only && priority >= 0 && priority < 7,
          "foreground context queries a known visible-only native layer");
  ui_scale_foreground_queries.push_back(priority);
  if (priority == ui_scale_foreground_failure)
    throw Il2CppExceptionWrapper(&thrown);
  return ui_scale_foreground[priority];
}

Il2CppObject* UiScaleScrollerInvoke(const MethodInfo* method, void* target, void** args, Il2CppException**,
                                    bool& handled)
{
  handled = method == ui_scale_normalized_method || method == ui_scale_notify_method;
  if (!handled)
    return nullptr;
  auto* smart   = static_cast<UiScaleScrollerObject*>(target);
  auto* content = reinterpret_cast<UiScaleRectObject*>(smart->content);
  if (method == ui_scale_normalized_method) {
    ++ui_scale_position_reads;
    ++smart->position_reads;
    ui_scale_position_box.value = {1, 1 - content->position.y / 3435.58545f};
    return &ui_scale_position_box.header;
  }
  const auto position = *static_cast<unity::Vector2*>(args[0]);
  Require(UiScaleNear(position, {1, 1 - content->position.y / 3435.58545f}),
          "recycling notification uses the actual current normalized position");
  ++smart->notifications;
  // Controlled native recycler: notifying a bottom viewport replaces the stale top pool rows.
  smart->current_index = std::min(7, std::max(0, int(content->position.y / 345)));
  smart->first_row     = std::max(0, smart->current_index - 2);
  return nullptr;
}
il2cpp::ArrayObject* UiScaleScrollerChildren(unity::GameObject* object, Il2CppReflectionType* type, bool inactive,
                                             const MethodInfo*)
{
  ++ui_scale_scroller_scans;
  Require(type && !inactive, "settled recycling discovery observes the active typed descendants");
  return reinterpret_cast<UiScaleGameObject*>(object)->scrollers;
}
unity::GameObject* UiScaleCanvasGameObject(unity::Component* canvas, const MethodInfo*)
{
  if (canvas->Is<FleetMeshSelector>())
    return reinterpret_cast<UiScaleSelectorObject*>(canvas)->owner;
  if (canvas->Is<unity::CanvasScaler>())
    return reinterpret_cast<UiScaleScalerObject*>(canvas)->object;
  return reinterpret_cast<UiScaleCanvasObject*>(canvas)->object;
}
bool UiScaleCanvasInTransition(CanvasController* canvas, const MethodInfo*)
{ return reinterpret_cast<UiScaleCanvasObject*>(canvas)->in_transition; }
unity::Vector2 UiScaleAnchoredPosition(unity::RectTransform* rect, const MethodInfo*)
{ return reinterpret_cast<UiScaleRectObject*>(rect)->position; }
CanvasController* UiScaleScrollerCanvas(SmartScrollerBase* smart, Il2CppReflectionType*, const MethodInfo*)
{ return reinterpret_cast<UiScaleScrollerObject*>(smart)->canvas; }
unity::GameObject* UiScaleLoadedObject(FleetMeshSelector* selector, const MethodInfo*)
{ return reinterpret_cast<UiScaleSelectorObject*>(selector)->object; }
unity::Transform* UiScaleObjectTransform(unity::GameObject* object, const MethodInfo*)
{
  ++ui_scale_hierarchy_reads;
  return reinterpret_cast<UiScaleGameObject*>(object)->transform;
}
Il2CppString* UiScaleObjectName(unity::GameObject* object, const MethodInfo*)
{ return reinterpret_cast<UiScaleGameObject*>(object)->name; }
unity::GameObject* UiScaleTransformObjectOwner(unity::Transform* transform, const MethodInfo*)
{ return reinterpret_cast<UiScaleRectObject*>(transform)->object; }
unity::Transform* UiScaleCanvasTransform(unity::Component* canvas, const MethodInfo*)
{
  ++ui_scale_hierarchy_reads;
  return reinterpret_cast<UiScaleCanvasObject*>(canvas)->transform;
}
Il2CppString* UiScaleCanvasName(CanvasController* canvas, const MethodInfo*)
{
  ++ui_scale_canvas_name_reads;
  return reinterpret_cast<UiScaleCanvasObject*>(canvas)->name;
}
int32_t UiScaleCanvasId(CanvasController* canvas, const MethodInfo*)
{ return reinterpret_cast<UiScaleCanvasObject*>(canvas)->instance_id; }
bool UiScaleCanvasVisible(CanvasController* canvas, const MethodInfo*)
{ return reinterpret_cast<UiScaleCanvasObject*>(canvas)->visible; }
bool UiScaleCanvasExclusive(CanvasController* canvas, const MethodInfo*)
{ return reinterpret_cast<UiScaleCanvasObject*>(canvas)->exclusive; }
bool UiScaleCanvasActive(CanvasController* canvas, const MethodInfo*)
{
  auto* value = reinterpret_cast<UiScaleCanvasObject*>(canvas);
  if (value->fail_active)
    throw Il2CppExceptionWrapper(&thrown);
  return value->active;
}
il2cpp::Object* UiScaleCanvasContext(CanvasController* canvas, const MethodInfo*)
{ return reinterpret_cast<UiScaleCanvasObject*>(canvas)->context; }
unity::Transform* UiScaleParent(unity::Transform* transform, const MethodInfo*)
{
  ++ui_scale_hierarchy_reads;
  return reinterpret_cast<UiScaleRectObject*>(transform)->parent;
}
unity::Vector2 UiScaleDelta(unity::RectTransform* transform, const MethodInfo*)
{ return reinterpret_cast<UiScaleRectObject*>(transform)->delta; }
void UiScaleSetDelta(unity::RectTransform* transform, unity::Vector2 delta, const MethodInfo*)
{
  auto* value  = reinterpret_cast<UiScaleRectObject*>(transform);
  value->delta = delta;
  ++value->delta_writes;
}
unity::Rect UiScaleBounds(unity::RectTransform* transform, const MethodInfo*)
{
  auto* value  = reinterpret_cast<UiScaleRectObject*>(transform);
  auto  bounds = value->bounds;
  if (value->applied_factor) {
    bounds.width /= *value->applied_factor;
    bounds.height /= *value->applied_factor;
  } else if (value->dynamic_rect && value->parent) {
    const auto parent = UiScaleBounds(reinterpret_cast<unity::RectTransform*>(value->parent), nullptr);
    bounds.width      = parent.width * (value->anchor_max.x - value->anchor_min.x) + value->delta.x;
    bounds.height     = parent.height * (value->anchor_max.y - value->anchor_min.y) + value->delta.y;
  }
  return bounds;
}
unity::RectTransform* UiScaleDockRect(UIFrameComponent* side, const MethodInfo*)
{ return reinterpret_cast<unity::RectTransform*>(reinterpret_cast<UiScaleCanvasObject*>(side)->transform); }
unity::Vector2 UiScaleDockDesiredSize(UIFrameResizeHandler* resizer, const MethodInfo*)
{ return reinterpret_cast<UiScaleDockResizerObject*>(resizer)->desired; }
float UiScaleDockPreferredWidth(UIFrameComponent* frame, const MethodInfo*)
{ return reinterpret_cast<UiScaleCanvasObject*>(frame)->preferred_width; }
float UiScaleDockMaxWidth(UIFrameManager* frames, const MethodInfo*)
{
  auto* manager = reinterpret_cast<UiScaleDockManagerObject*>(frames);
  const auto minimum = reinterpret_cast<UiScaleCanvasObject*>(manager->main_frame)->minimum_width;
  return std::min(UiScaleDockPreferredWidth(manager->side, nullptr),
                  UiScaleBounds(manager->root, nullptr).width - minimum);
}
void UiScaleDockResize(UIFrameManager* frames, float desired, const MethodInfo*)
{
  auto*      manager = reinterpret_cast<UiScaleDockManagerObject*>(frames);
  auto*      side    = reinterpret_cast<UiScaleRectObject*>(UiScaleDockRect(manager->side, nullptr));
  const auto root    = UiScaleBounds(manager->root, nullptr).width;
  // Native writes paired anchors after applying the side minimum, side preferred width and main minimum.
  const auto minimum          = reinterpret_cast<UiScaleCanvasObject*>(manager->side)->minimum_width;
  const auto fraction         = std::clamp(desired, minimum, UiScaleDockMaxWidth(frames, nullptr)) / root;
  side->anchor_max.x          = fraction;
  manager->main->anchor_min.x = fraction;
  ++manager->writes;
}
float UiScaleDockMinWidth(UIFrameComponent* frame, const MethodInfo*)
{ return reinterpret_cast<UiScaleCanvasObject*>(frame)->minimum_width; }
unity::Vector2 UiScaleAnchorMin(unity::RectTransform* transform, const MethodInfo*)
{ return reinterpret_cast<UiScaleRectObject*>(transform)->anchor_min; }
unity::Vector2 UiScaleAnchorMax(unity::RectTransform* transform, const MethodInfo*)
{ return reinterpret_cast<UiScaleRectObject*>(transform)->anchor_max; }
unity::Vector3 UiScaleLocalScale(unity::Transform* transform, const MethodInfo*)
{
  auto* value = reinterpret_cast<UiScaleTransformObject*>(transform);
  if (value->fail_read)
    throw Il2CppExceptionWrapper(&thrown);
  return value->scale;
}
void UiScaleSetLocalScale(unity::Transform* transform, unity::Vector3 scale, const MethodInfo*)
{
  auto* value = reinterpret_cast<UiScaleTransformObject*>(transform);
  ++value->writes;
  value->scale = scale;
}
void UiScaleSetFactor(unity::CanvasScaler* scaler, float factor, const MethodInfo*)
{
  auto* value = reinterpret_cast<UiScaleScalerObject*>(scaler);
  ++value->writes;
  value->factor = factor;
}
float UiScaleFactor(unity::CanvasScaler* scaler, const MethodInfo*)
{ return reinterpret_cast<UiScaleScalerObject*>(scaler)->factor; }
unity::Canvas* UiScaleRootCanvas(unity::GameObject* object, Il2CppReflectionType*, const MethodInfo*)
{ return reinterpret_cast<UiScaleGameObject*>(object)->canvas; }
float UiScaleAppliedFactor(unity::Canvas* canvas, const MethodInfo*)
{ return *reinterpret_cast<UiScaleRootCanvasObject*>(canvas)->applied_factor; }
void UiScaleApplyFactor(unity::CanvasScaler* scaler, float factor, const MethodInfo*)
{
  auto* value = reinterpret_cast<UiScaleScalerObject*>(scaler);
  ++value->immediate_writes;
  if (value->fail_apply)
    throw Il2CppExceptionWrapper(&thrown);
  if (value->skip_apply)
    return;
  value->factor         = factor;
  value->applied_factor = factor;
}

void UiScaleNativeCases(std::string_view mode)
{
  ResetUiScaleState();
  const bool missing_local = mode == "scale-missing-local";
  Require(missing_local || mode == "scale-native", "unknown scale fixture mode");
  auto&       transform_class      = Define("UnityEngine", "Transform", IL2CPP_TYPE_CLASS, &unity_object_class);
  auto&       rect_transform_class = Define("UnityEngine", "RectTransform", IL2CPP_TYPE_CLASS, &transform_class);
  auto&       vector2_class  = Define("UnityEngine", "Vector2", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(unity::Vector2));
  auto&       rect_class     = Define("UnityEngine", "Rect", IL2CPP_TYPE_VALUETYPE, nullptr, sizeof(unity::Rect));
  auto& selector_class = Define("Digit.Prime.Navigation", "FleetMeshSelector", IL2CPP_TYPE_CLASS, &component_class);
  auto&       pip_owner      = Define("Digit.Prime.Navigation", "FleetPipSelector", IL2CPP_TYPE_CLASS, &object_class);
  auto&       pip_base       = Define("Digit.Prime.Navigation", "AbstractEntityMesh", IL2CPP_TYPE_CLASS, &object_class);
  auto&       pip_class      = Define("", "FleetMesh", IL2CPP_TYPE_CLASS, &pip_base);
  pip_class.klass.declaringType = &pip_owner.klass;
  pip_owner.nested.push_back(&pip_class.klass);
  AddField(selector_class, "_activeMeshObject", pip_class, offsetof(UiScaleSelectorObject, pip));
  AddField(pip_base, "_object", game_object_class, offsetof(UiScalePipObject, object));
  auto& scene_objects                     = Define("UnityEngine", "Object[]", IL2CPP_TYPE_SZARRAY, &array_class);
  scene_objects.klass.byval_arg.data.type = T(unity_object_class);
  AddMethod(unity_object_class, "FindObjectsOfType", reinterpret_cast<void*>(&UiScaleFindSelectors), T(scene_objects),
            {T(type_class)}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  auto&       screen_class   = Define("Digit.Client.UI", "ScreenManager", IL2CPP_TYPE_CLASS, &unity_object_class);
  static ScreenManager* screen_instance = nullptr;
  screen_class.klass.static_fields      = &screen_instance;
  AddField(screen_class, "s_instance", screen_class, 0, true);
  auto&       behaviour_class = Define("UnityEngine", "Behaviour", IL2CPP_TYPE_CLASS, &component_class);
  auto&       canvas_class    = Define("Digit.Client.UI", "CanvasController", IL2CPP_TYPE_CLASS, &behaviour_class);
  auto&       hub_class       = Define("Digit.Client.Core", "Hub", IL2CPP_TYPE_CLASS, &object_class);
  auto&       sections_class  = Define("Digit.Client.Sections", "SectionManager", IL2CPP_TYPE_CLASS, &object_class);
  const auto& sections_get    = AddMethod(hub_class, "get_SectionManager", reinterpret_cast<void*>(&UiScaleSections),
                                          T(sections_class), {}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddProperty(hub_class, "SectionManager", &sections_get);
  AddMethod(sections_class, "get_CurrentSection", reinterpret_cast<void*>(&UiScaleSection), T(int_class), {});
  AddMethod(sections_class, "get_IsSectionChangeInProgress", reinterpret_cast<void*>(&UiScaleSectionChanging),
            T(bool_class), {});
  AddMethod(screen_class, "GetTopCanvas", reinterpret_cast<void*>(&UiScaleForeground), T(canvas_class),
            {T(int_class), T(bool_class)}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  ui_scale_sections.klass = &sections_class.klass;
  auto& navigation_sections =
      Define("Digit.Prime.Navigation", "NavigationSectionManager", IL2CPP_TYPE_CLASS, &behaviour_class);
  auto& overlay_class =
      Define("Digit.Prime.Navigation", "NavigationOverlayCanvas", IL2CPP_TYPE_CLASS, &behaviour_class);
  auto& navigation_instance =
      AddMethod(navigation_sections, "get_Instance", reinterpret_cast<void*>(&UiScaleNavigationSections),
                T(navigation_sections), {}, METHOD_ATTRIBUTE_PUBLIC | METHOD_ATTRIBUTE_STATIC);
  AddProperty(navigation_sections, "Instance", &navigation_instance);
  auto& navigation_manager =
      AddMethod(navigation_sections, "get_NavigationManager", reinterpret_cast<void*>(&UiScaleNavigationManager),
                T(warp_navigation_class), {});
  AddProperty(navigation_sections, "NavigationManager", &navigation_manager);
  auto& entity_overlay = AddMethod(warp_navigation_class, "get_EntityUICanvas",
                                   reinterpret_cast<void*>(&UiScaleEntityOverlay), T(overlay_class), {});
  AddProperty(warp_navigation_class, "EntityUICanvas", &entity_overlay);
  auto& entity_controller = AddMethod(overlay_class, "get_Controller",
                                      reinterpret_cast<void*>(&UiScaleEntityController), T(canvas_class), {});
  AddProperty(overlay_class, "Controller", &entity_controller);
  ui_scale_navigation_sections.klass   = &navigation_sections.klass;
  ui_scale_entity_overlay.header.klass = &overlay_class.klass;
  auto& fleet_class = Define("Digit.PrimeServer.Models", "FleetDeployedData", IL2CPP_TYPE_CLASS, &object_class);
  auto& fleet_widget_class =
      Define("Digit.Prime.Navigation", "NavigationFleetWidget", IL2CPP_TYPE_CLASS, &behaviour_class);
  auto& text_class = Define("TMPro", "TextMeshProUGUI", IL2CPP_TYPE_CLASS, &behaviour_class);
  auto& fleet_context =
      AddMethod(fleet_widget_class, "get_Context", reinterpret_cast<void*>(&UiScaleFleetContext), T(fleet_class), {});
  AddProperty(fleet_widget_class, "Context", &fleet_context);
  AddField(fleet_widget_class, "_widgetInnerParentObject", game_object_class, offsetof(UiScaleFleetLabelWidget, inner));
  AddField(fleet_widget_class, "_fleetNameUIText", text_class, offsetof(UiScaleFleetLabelWidget, name));
  AddField(fleet_widget_class, "_fleetLevelUIText", text_class, offsetof(UiScaleFleetLabelWidget, level));
  auto& scaler_class      = Define("UnityEngine.UI", "CanvasScaler", IL2CPP_TYPE_CLASS, &behaviour_class);
  auto& frame_class       = Define("Digit.Client.UI", "UIFrameComponent", IL2CPP_TYPE_CLASS, &behaviour_class);
  auto& resizer_class     = Define("Digit.Client.UI", "UIFrameResizeHandler", IL2CPP_TYPE_CLASS, &behaviour_class);
  auto& frame_manager     = Define("Digit.Client.UI", "UIFrameManager", IL2CPP_TYPE_CLASS, &object_class);
  auto& loaded            = AddMethod(selector_class, "get_LoadedObject", reinterpret_cast<void*>(&UiScaleLoadedObject),
                                      T(game_object_class), {});
  AddProperty(selector_class, "LoadedObject", &loaded);
  auto& object_transform = AddMethod(game_object_class, "get_transform",
                                     reinterpret_cast<void*>(&UiScaleObjectTransform), T(transform_class), {});
  AddProperty(game_object_class, "transform", &object_transform);
  auto& object_name =
      AddMethod(game_object_class, "get_name", reinterpret_cast<void*>(&UiScaleObjectName), T(string_class), {});
  AddProperty(game_object_class, "name", &object_name);
  auto& transform_object = AddMethod(transform_class, "get_gameObject",
                                     reinterpret_cast<void*>(&UiScaleTransformObjectOwner), T(game_object_class), {});
  AddProperty(transform_class, "gameObject", &transform_object);
  const MethodInfo* get_scale = nullptr;
  if (!missing_local) {
    auto& getter =
        AddMethod(transform_class, "get_localScale", reinterpret_cast<void*>(&UiScaleLocalScale), T(vec3_class), {});
    getter.invoker_method = &WarpInvokerSentinel;
    get_scale             = &getter;
  }
  auto& set_scale = AddMethod(transform_class, "set_localScale", reinterpret_cast<void*>(&UiScaleSetLocalScale),
                              T(void_class), {T(vec3_class)});
  AddProperty(transform_class, "localScale", get_scale, &set_scale);
  auto& set_factor = AddMethod(scaler_class, "set_scaleFactor", reinterpret_cast<void*>(&UiScaleSetFactor),
                               T(void_class), {T(float_class)});
  auto& get_factor =
      AddMethod(scaler_class, "get_scaleFactor", reinterpret_cast<void*>(&UiScaleFactor), T(float_class), {});
  AddProperty(scaler_class, "scaleFactor", &get_factor, &set_factor);
  AddMethod(scaler_class, "SetScaleFactor", reinterpret_cast<void*>(&UiScaleApplyFactor), T(void_class),
            {T(float_class)});
  auto& root_canvas_class = Define("UnityEngine", "Canvas", IL2CPP_TYPE_CLASS, &behaviour_class);
  AddField(scaler_class, "m_Canvas", root_canvas_class, offsetof(UiScaleScalerObject, canvas));
  auto& get_applied = AddMethod(root_canvas_class, "get_scaleFactor", reinterpret_cast<void*>(&UiScaleAppliedFactor),
                                T(float_class), {});
  AddProperty(root_canvas_class, "scaleFactor", &get_applied);
  AddField(screen_class, "m_canvasRootScaler", scaler_class, offsetof(UiScaleScreenObject, scaler));
  AddField(screen_class, "_frameManager", frame_manager, offsetof(UiScaleScreenObject, frames));
  AddField(frame_manager, "_mainFrame", frame_class, offsetof(UiScaleDockManagerObject, main_frame));
  AddField(frame_manager, "_sideFrame", frame_class, offsetof(UiScaleDockManagerObject, side));
  AddField(frame_manager, "_sideFrameResizer", resizer_class, offsetof(UiScaleDockManagerObject, resizer));
  AddField(frame_manager, "_canvasRoot", rect_transform_class, offsetof(UiScaleDockManagerObject, root));
  AddField(resizer_class, "_isDragging", bool_class, offsetof(UiScaleDockResizerObject, dragging));
  auto& frame_rect = AddMethod(frame_class, "get_RectTransform", reinterpret_cast<void*>(&UiScaleDockRect),
                               T(rect_transform_class), {});
  AddProperty(frame_class, "RectTransform", &frame_rect);
  auto& min_width =
      AddMethod(frame_class, "get_MinWidth", reinterpret_cast<void*>(&UiScaleDockMinWidth), T(float_class), {});
  AddProperty(frame_class, "MinWidth", &min_width);
  auto& preferred_width = AddMethod(frame_class, "get_PreferredWidth",
                                    reinterpret_cast<void*>(&UiScaleDockPreferredWidth), T(float_class), {});
  AddProperty(frame_class, "PreferredWidth", &preferred_width);
  AddField(frame_class, "_minWidth", float_class, offsetof(UiScaleCanvasObject, minimum_width));
  AddField(frame_class, "_preferredWidth", float_class, offsetof(UiScaleCanvasObject, preferred_width));
  AddMethod(resizer_class, "get_DesiredSize", reinterpret_cast<void*>(&UiScaleDockDesiredSize), T(vector2_class), {});
  AddMethod(frame_manager, "ResizeSideFrame", reinterpret_cast<void*>(&UiScaleDockResize), T(void_class),
            {T(float_class)});
  AddMethod(frame_manager, "GetMaxSideFrameWidth", reinterpret_cast<void*>(&UiScaleDockMaxWidth), T(float_class), {});
  auto& canvas_name =
      AddMethod(canvas_class, "get_name", reinterpret_cast<void*>(&UiScaleCanvasName), T(string_class), {});
  AddProperty(canvas_class, "name", &canvas_name);
  AddMethod(canvas_class, "GetInstanceID", reinterpret_cast<void*>(&UiScaleCanvasId), T(int_class), {});
  auto& canvas_visible =
      AddMethod(canvas_class, "get_Visible", reinterpret_cast<void*>(&UiScaleCanvasVisible), T(bool_class), {});
  AddProperty(canvas_class, "Visible", &canvas_visible);
  AddMethod(canvas_class, "get_ExclusiveInput", reinterpret_cast<void*>(&UiScaleCanvasExclusive), T(bool_class), {});
  const auto& canvas_active = AddMethod(behaviour_class, "get_isActiveAndEnabled",
                                        reinterpret_cast<void*>(&UiScaleCanvasActive), T(bool_class), {});
  AddProperty(behaviour_class, "isActiveAndEnabled", &canvas_active);
  auto& canvas_context =
      AddMethod(canvas_class, "get_Context", reinterpret_cast<void*>(&UiScaleCanvasContext), T(object_class), {});
  AddProperty(canvas_class, "Context", &canvas_context);
  auto& parent_get =
      AddMethod(transform_class, "get_parent", reinterpret_cast<void*>(&UiScaleParent), T(transform_class), {});
  AddProperty(transform_class, "parent", &parent_get);
  auto& delta_get =
      AddMethod(rect_transform_class, "get_sizeDelta", reinterpret_cast<void*>(&UiScaleDelta), T(vector2_class), {});
  auto& delta_set = AddMethod(rect_transform_class, "set_sizeDelta", reinterpret_cast<void*>(&UiScaleSetDelta),
                              T(void_class), {T(vector2_class)});
  AddProperty(rect_transform_class, "sizeDelta", &delta_get, &delta_set);
  auto& rect_get =
      AddMethod(rect_transform_class, "get_rect", reinterpret_cast<void*>(&UiScaleBounds), T(rect_class), {});
  AddProperty(rect_transform_class, "rect", &rect_get);
  auto& min_get = AddMethod(rect_transform_class, "get_anchorMin", reinterpret_cast<void*>(&UiScaleAnchorMin),
                            T(vector2_class), {});
  auto& max_get = AddMethod(rect_transform_class, "get_anchorMax", reinterpret_cast<void*>(&UiScaleAnchorMax),
                            T(vector2_class), {});
  AddProperty(rect_transform_class, "anchorMin", &min_get);
  AddProperty(rect_transform_class, "anchorMax", &max_get);
  // CanvasController inherits Component::transform(); its bound accessor resolves
  // on Component, rather than a property redeclared only on the derived canvas.
  auto& canvas_transform = AddMethod(component_class, "get_transform", reinterpret_cast<void*>(&UiScaleCanvasTransform),
                                     T(transform_class), {});
  AddProperty(component_class, "transform", &canvas_transform);
  auto& canvas_object = AddMethod(component_class, "get_gameObject", reinterpret_cast<void*>(&UiScaleCanvasGameObject),
                                  T(game_object_class), {});
  AddProperty(component_class, "gameObject", &canvas_object);
  AddMethod(canvas_class, "get_InTransition", reinterpret_cast<void*>(&UiScaleCanvasInTransition), T(bool_class), {});
  auto& visibility_class   = Define("Digit.Client.UI", "VisibilityState", IL2CPP_TYPE_VALUETYPE, nullptr, 4);
  visibility_class.is_enum = true;
  AddField(canvas_class, "_state", visibility_class, offsetof(UiScaleCanvasObject, state));
  AddField(canvas_class, "m_visible", bool_class, offsetof(UiScaleCanvasObject, requested_visible));
  auto& anchored_get = AddMethod(rect_transform_class, "get_anchoredPosition",
                                 reinterpret_cast<void*>(&UiScaleAnchoredPosition), T(vector2_class), {});
  AddProperty(rect_transform_class, "anchoredPosition", &anchored_get);
  auto& smart_class = Define("Digit.Client.UI", "SmartScrollerBase", IL2CPP_TYPE_CLASS, &component_class);
  auto& grid_class  = Define("Digit.Client.UI", "SmartScrollerGrid", IL2CPP_TYPE_CLASS, &smart_class);
  AddField(smart_class, "_isInitialized", bool_class, offsetof(UiScaleScrollerObject, initialized));
  AddField(smart_class, "_isReadyForInitialization", bool_class, offsetof(UiScaleScrollerObject, ready));
  AddField(smart_class, "_regeneratingContent", bool_class, offsetof(UiScaleScrollerObject, regenerating));
  AddField(smart_class, "_spawnerCoroutine", object_class, offsetof(UiScaleScrollerObject, spawning));
  AddField(smart_class, "_dataHeldWhilstInitializing", object_class, offsetof(UiScaleScrollerObject, initializing));
  AddField(smart_class, "_viewport", rect_transform_class, offsetof(UiScaleScrollerObject, viewport));
  AddField(smart_class, "_content", rect_transform_class, offsetof(UiScaleScrollerObject, content));
  AddField(smart_class, "_screenWidth", float_class, offsetof(UiScaleScrollerObject, screen_width));
  AddField(smart_class, "_screenHeight", float_class, offsetof(UiScaleScrollerObject, screen_height));
  AddMethod(component_class, "GetComponentInParent", reinterpret_cast<void*>(&UiScaleScrollerCanvas), T(canvas_class),
            {T(type_class)});
  auto& normalized =
      AddMethod(smart_class, "get_NormalizedPosition", reinterpret_cast<void*>(&NativeTarget), T(vector2_class), {});
  auto& notify = AddMethod(smart_class, "OnValueChangedCallback", reinterpret_cast<void*>(&NativeTarget), T(void_class),
                           {T(vector2_class)});
  normalized.invoker_method = notify.invoker_method = &WarpInvokerSentinel;
  ui_scale_normalized_method                        = &normalized;
  ui_scale_notify_method                            = &notify;
  ui_scale_position_box.header.klass                = &vector2_class.klass;
  for (auto* method : game_object_class.methods) {
    if (std::string_view(method->name) == "GetComponentsInChildren") {
      auto* mutable_method                 = const_cast<MethodInfo*>(method);
      mutable_method->methodPointer        = reinterpret_cast<Il2CppMethodPointer>(&UiScaleScrollerChildren);
      mutable_method->virtualMethodPointer = mutable_method->methodPointer;
    } else if (std::string_view(method->name) == "GetComponent") {
      auto* mutable_method                 = const_cast<MethodInfo*>(method);
      mutable_method->return_type          = T(component_class);
      mutable_method->methodPointer        = reinterpret_cast<Il2CppMethodPointer>(&UiScaleRootCanvas);
      mutable_method->virtualMethodPointer = mutable_method->methodPointer;
    }
  }

  UiScaleTransformObject model{{&transform_class.klass}}, empty{{&transform_class.klass}},
      failed{{&transform_class.klass}};
  empty.scale      = {};
  failed.fail_read = true;
  UiScaleGameObject     object{{&game_object_class.klass}, reinterpret_cast<unity::Transform*>(&model)};
  UiScaleGameObject     empty_object{{&game_object_class.klass}, reinterpret_cast<unity::Transform*>(&empty)};
  UiScaleGameObject     failed_object{{&game_object_class.klass}, reinterpret_cast<unity::Transform*>(&failed)};
  UiScaleGameObject     no_transform{{&game_object_class.klass}};
  UiScaleSelectorObject selector{{&selector_class.klass}, reinterpret_cast<unity::GameObject*>(&object)};
  UiScaleSelectorObject empty_selector{{&selector_class.klass}, reinterpret_cast<unity::GameObject*>(&empty_object)};
  UiScaleSelectorObject failed_selector{{&selector_class.klass}, reinterpret_cast<unity::GameObject*>(&failed_object)};
  UiScaleSelectorObject no_transform_selector{{&selector_class.klass},
                                              reinterpret_cast<unity::GameObject*>(&no_transform)};
  UiScaleSelectorObject no_object_selector{{&selector_class.klass}};
  fleet_native_widgets[&selector_class.klass] = {&selector.header, &empty_selector.header, &failed_selector.header,
                                                 &no_transform_selector.header, &no_object_selector.header};
  const auto roots                            = warp_roots.size();
  Config::Get().graphics.ui_scale_ship        = 1.0f;
  Require(UiScaleConsumerSetShip(2.0f), "valid ship setting is accepted");
  if (missing_local) {
    Require(model.writes == 0 && empty.writes == 0 && failed.writes == 0 && model.scale.x == 2,
            "unavailable local-scale observation cannot collapse loaded models to default zero");
    fleet_native_widgets.clear();
    ResetUiScaleState();
    return;
  }
  Require(model.writes == 1 && model.scale.x == 4 && model.scale.y == 6 && model.scale.z == 8,
          "actual loaded-model consumer applies new/old ratio to every axis");
  Require(empty.writes == 1 && empty.scale.x == 0 && failed.writes == 0 && failed.scale.x == 2,
          "known zero scale remains valid while failed getter is skipped");
  Require(UiScaleConsumerSetShip(3.0f) && model.scale.x == 6 && model.scale.y == 9 && model.scale.z == 12,
          "repeated setting changes preserve original model proportions");
  Require(UiScaleConsumerSetShip(1.0f) && model.scale.x == 2 && model.scale.y == 3 && model.scale.z == 4,
          "resetting the ship multiplier restores loaded model proportions");
  Config::Get().graphics.ui_scale_ship = .5f;
  UiScaleShipFrame();
  Require(UiScaleNear(model.scale, {1.0f, 1.5f, 2.0f}), "a TOML reload rescales already loaded ships");
  const auto reload_writes = model.writes;
  UiScaleShipFrame();
  Require(model.writes == reload_writes, "unchanged ship configuration applies the ratio only once");
  Require(UiScaleConsumerSetShip(1.0f), "restore the ship fixture scale");
  const auto writes = model.writes;
  for (const auto invalid_previous : {0.0f, -1.0f, std::numeric_limits<float>::quiet_NaN()}) {
    Config::Get().graphics.ui_scale_ship = invalid_previous;
    Require(UiScaleConsumerSetShip(1.0f) && Config::Get().graphics.ui_scale_ship == 1.0f && model.writes == writes,
            "valid positive setting recovers an unusable previous value without guessing a loaded-model ratio");
  }
  Require(!UiScaleConsumerSetShip(0.0f) && !UiScaleConsumerSetShip(-1.0f)
              && !UiScaleConsumerSetShip(std::numeric_limits<float>::infinity())
              && Config::Get().graphics.ui_scale_ship == 1.0f && model.writes == writes,
          "invalid new ship settings are refused");
  UiScaleTransformObject triangle{{&transform_class.klass}}, replacement{{&transform_class.klass}};
  UiScaleGameObject      triangle_object{{&game_object_class.klass}, reinterpret_cast<unity::Transform*>(&triangle)};
  UiScaleGameObject replacement_object{{&game_object_class.klass}, reinterpret_cast<unity::Transform*>(&replacement)};
  UiScalePipObject  pip{{&pip_class.klass}, reinterpret_cast<unity::GameObject*>(&triangle_object)};
  UiScalePipObject  stale_pip{{&pip_class.klass}, reinterpret_cast<unity::GameObject*>(&replacement_object)};
  no_object_selector.pip          = reinterpret_cast<FleetPipMesh*>(&stale_pip);
  selector.pip                    = reinterpret_cast<FleetPipMesh*>(&pip);
  selector.owner                  = reinterpret_cast<unity::GameObject*>(&no_transform);
  auto& tracked_selectors         = fleet_native_widgets[&selector_class.klass];
  tracked_selectors               = {&selector.header, &no_object_selector.header};
  ui_scale_selectors.header.klass = &scene_objects.klass;
  ui_scale_selectors.values[0]    = &selector.header;
  const auto select_pip           = [&] {
    FleetMeshSelector_SetActiveFleetMesh_Hook([](auto...) {}, reinterpret_cast<FleetMeshSelector*>(&selector), nullptr,
                                              nullptr, nullptr, nullptr, false, 0);
  };
  const auto invoke_before = std::exchange(
      tow_runtime_invoke_override,
      +[](const MethodInfo* method, void* target, void**, Il2CppException** exception, bool& handled) -> Il2CppObject* {
        if (std::string_view(method->name) != "get_localScale")
          return nullptr;
        handled               = true;
        const auto* transform = static_cast<const UiScaleTransformObject*>(target);
        if (transform->fail_read) {
          *exception = &thrown;
          return nullptr;
        }
        warp_vector_box.value = transform->scale;
        return &warp_vector_box.header;
      });
  select_pip();
  Require(triangle.writes == 0 && ship_icon_scales.empty(), "native icon size needs no writes or retained objects");
  Config::Get().graphics.ui_scale_ship_icon = 2.0f;
  visual_dead_object                        = &triangle_object.header;
  select_pip();
  Require(triangle.writes == 0 && ship_icon_scales.empty(), "destroyed pip wrappers are ignored");
  visual_dead_object = &no_object_selector.header;
  ShipIconScaleFrame();
  visual_dead_object = nullptr;
  Require(UiScaleNear(triangle.scale, {4, 6, 8}) && model.writes == writes && replacement.writes == 0
              && ui_scale_selector_scans == 0,
          "first enable resizes only live tracked pips without searching the scene");
  tracked_selectors = {&selector.header};
  select_pip();
  Require(triangle.writes == 1, "reselecting a pooled pip does not compound its size");
  pip.object = reinterpret_cast<unity::GameObject*>(&replacement_object);
  select_pip();
  Require(UiScaleNear(replacement.scale, {4, 6, 8}), "newly selected pips use the current icon size");
  Config::Get().graphics.ui_scale_ship_icon = .5f;
  ShipIconScaleFrame();
  Require(UiScaleNear(triangle.scale, {1, 1.5f, 2}) && UiScaleNear(replacement.scale, triangle.scale),
          "TOML reload updates visible and pooled icons from their native sizes");
  Config::Get().graphics.ui_scale_ship_icon = 1.0f;
  select_pip();
  Require(UiScaleNear(replacement.scale, {2, 3, 4}) && ship_icon_scales.size() == 1,
          "reselection also restores a modified pip at native icon size");
  ShipIconScaleFrame();
  Require(UiScaleNear(triangle.scale, {2, 3, 4}) && UiScaleNear(replacement.scale, triangle.scale)
              && model.writes == writes && ship_icon_scales.empty() && ui_scale_selector_scans == 0,
          "reset restores both authored pip sizes and releases the weak handles independently of the hull");
  visual_active                             = false;
  Config::Get().graphics.ui_scale_ship_icon = 2.0f;
  ShipIconScaleFrame();
  visual_active = true;
  Require(ship_icon_scales.empty() && ui_scale_selector_scans == 0,
          "inactive tracked selectors are skipped without a scene search");
  Config::Get().graphics.ui_scale_ship_icon = 1.0f;
  ShipIconScaleFrame();
  tracked_selectors.clear();
  Config::Get().graphics.ui_scale_ship_icon = 2.0f;
  ShipIconScaleFrame();
  Require(ship_icon_scales.empty() && ui_scale_selector_scans == 0,
          "a healthy empty selector registry needs no scene search");
  Config::Get().graphics.ui_scale_ship_icon = 1.0f;
  ShipIconScaleFrame();
  ui_scale_selector_tracking           = false;
  const auto original_step             = Config::Get().graphics.ui_scale_step;
  Config::Get().graphics.ui_scale_step = .25f;
  UiScaleConsumerAdjustShipIcon(true);
  Require(Config::Get().graphics.ui_scale_ship_icon == 1.25f && UiScaleNear(replacement.scale, {2.5f, 3.75f, 5})
              && model.writes == writes && ui_scale_selector_scans == 1,
          "the icon shortcut falls back to one scene search when tracking is unavailable");
  UiScaleConsumerAdjustShipIcon(false);
  Require(Config::Get().graphics.ui_scale_ship_icon == 1.0f && UiScaleNear(replacement.scale, {2, 3, 4})
              && ui_scale_selector_scans == 1,
          "one reverse icon shortcut step restores native size");
  ui_scale_selector_tracking = true;
  tracked_selectors          = {&selector.header};
  selector.owner             = nullptr;
  UiScaleConsumerAdjustShipIcon(true);
  Require(UiScaleNear(replacement.scale, {2.5f, 3.75f, 5}) && ui_scale_selector_scans == 2,
          "an unknown selector hierarchy falls back to the active scene set");
  UiScaleConsumerAdjustShipIcon(false);
  Config::Get().graphics.ui_scale_step = original_step;

  {
    UiScaleRectObject inner_root{{{&rect_transform_class.klass}, {1, 1, 1}}};
    auto*             inner_transform = reinterpret_cast<unity::Transform*>(&inner_root);
    UiScaleGameObject inner_object{{&game_object_class.klass}, inner_transform};
    UiScaleRectObject label_root{{{&rect_transform_class.klass}}, inner_transform};
    auto*             root_transform = reinterpret_cast<unity::Transform*>(&label_root);
    const auto        native_scale   = label_root.transform.scale;
    UiScaleRectObject mission_marker{{{&rect_transform_class.klass}, {3, 2, 1}}, inner_transform};
    // The four nameplate parts share one parent, with the mission marker on a sibling branch.
    constexpr std::array<unity::Vector2, 4>          part_sizes{{{48, 12}, {12, 12}, {80, 16}, {12, 10}}};
    std::array<UiScaleRectObject, part_sizes.size()> parts{};
    for (size_t i = 0; i < parts.size(); ++i) {
      parts[i].transform.header.klass = &rect_transform_class.klass;
      parts[i].transform.scale = {1, 1, 1};
      parts[i].parent          = root_transform;
      parts[i].delta           = part_sizes[i];
    }
    UiScaleCanvasObject     name{{&text_class.klass}, nullptr, reinterpret_cast<unity::Transform*>(&parts[0])};
    UiScaleCanvasObject     level{{&text_class.klass}, nullptr, reinterpret_cast<unity::Transform*>(&parts[1])};
    UiScaleFleetLabelWidget widget{{&fleet_widget_class.klass},
                                   nullptr,
                                   reinterpret_cast<unity::GameObject*>(&inner_object),
                                   reinterpret_cast<unity::TextMeshProUGUI*>(&name),
                                   reinterpret_cast<unity::TextMeshProUGUI*>(&level)};
    Il2CppObject            fleet{&fleet_class.klass};
    auto*                   label_widget     = reinterpret_cast<NavigationFleetWidget*>(&widget);
    auto&                   setting          = Config::Get().graphics.ui_scale_ship_label;
    const auto              previous_setting = setting;
    const auto              previous_native = ui_scale_native_factor, previous_hud = ui_scale_hud_factor,
                            previous_menu = ui_scale_menu_factor;
    setting                               = 0.0f;
    ui_scale_native_factor                = .75f;
    ui_scale_hud_factor                   = .5f;
    ui_scale_menu_factor                  = .8f;
    ship_label_scale_installed            = true;
    BindShipLabelScale(label_widget);
    Require(ship_label_scales.empty() && label_root.transform.writes == 0,
            "ship labels wait for the pooled widget to bind a fleet");

    const auto hierarchy_reads = ui_scale_hierarchy_reads;
    widget.fail_context        = true;
    BindShipLabelScale(label_widget);
    Require(ship_label_scales.size() == 1 && warp_roots.size() == roots + 1,
            "an unavailable fleet context keeps only the widget for retry");
    widget.fail_context = false;
    BindShipLabelScale(label_widget);
    Require(ship_label_scales.empty(), "an unavailable context is checked again before deferring");

    widget.fleet = reinterpret_cast<FleetDeployedData*>(&fleet);
    BindShipLabelScale(label_widget);
    ReleaseShipLabelScale(label_widget);
    Require(ship_label_scales.empty() && warp_roots.size() == roots && ui_scale_hierarchy_reads == hierarchy_reads,
            "releasing a Follow HUD widget needs no nameplate discovery or restoration");

    parts[0].parent = inner_transform;
    BindShipLabelScale(label_widget);
    Require(warp_roots.size() == roots + 1 && ui_scale_hierarchy_reads == hierarchy_reads,
            "Follow HUD keeps only the widget without walking the nameplate");
    setting = 1.0f;
    ShipLabelScaleFrame();
    Require(ship_label_scales.empty() && label_root.transform.writes == 0 && inner_root.transform.writes == 0,
            "the first custom size rejects text on different branches");
    parts[1].parent = inner_transform;
    BindShipLabelScale(label_widget);
    Require(ship_label_scales.empty() && inner_root.transform.writes == 0,
            "the shared plate must be narrower than the entire inner widget");
    parts[0].parent = parts[1].parent = root_transform;
    setting                           = 0.0f;
    const auto before_follow          = ui_scale_hierarchy_reads;
    const auto context_reads          = widget.context_reads;
    BindShipLabelScale(label_widget);
    BindShipLabelScale(label_widget);
    ShipLabelScaleFrame();
    Require(widget.context_reads == context_reads + 1 && ui_scale_hierarchy_reads == before_follow
                && warp_roots.size() == roots + 1,
            "repeat binds and a native sweep reuse the confirmed binding without walking the plate");
    const auto nameplate_at_size = [&](float expected_factor) {
      const auto expected_root_scale = native_scale * expected_factor;
      for (size_t i = 0; i < parts.size(); ++i) {
        const auto&          part                = parts[i];
        const auto*          root                = reinterpret_cast<const UiScaleRectObject*>(part.parent);
        const auto           rendered_root_scale = root->transform.scale * ui_scale_hud_factor;
        const unity::Vector2 rendered{part.delta.x * part.transform.scale.x * rendered_root_scale.x,
                                      part.delta.y * part.transform.scale.y * rendered_root_scale.y};
        const unity::Vector2 expected{part_sizes[i].x * expected_root_scale.x, part_sizes[i].y * expected_root_scale.y};
        if (!UiScaleNear(part.delta, part_sizes[i]) || !UiScaleNear(part.transform.scale, {1, 1, 1})
            || !UiScaleNear(rendered, expected))
          return false;
      }
      return true;
    };
    Require(nameplate_at_size(.5f) && label_root.transform.writes == 0,
            "Follow HUD uses the authored scale for the whole nameplate");
    ui_scale_hud_factor = 1.2f;
    ShipLabelScaleFrame();
    Require(nameplate_at_size(1.2f) && label_root.transform.writes == 0,
            "the authored nameplate inherits live HUD scaling");

    const auto label_saved = fleet_native_save_calls;
    const auto label_step  = std::exchange(Config::Get().graphics.ui_scale_step, .05f);
    ui_scale_native_factor = 0.0f;
    AdjustUiShipLabelScale(true);
    Require(setting == 0.0f && fleet_native_save_calls == label_saved,
            "a label shortcut leaves Follow HUD active until the rendered scale is known");
    ui_scale_native_factor = .75f;
    AdjustUiShipLabelScale(true);
    Require(ui_scale_hierarchy_reads > before_follow && UiScaleNear(setting, 1.65f)
                && nameplate_at_size(1.2f + .75f * .05f)
                && fleet_native_save_calls == label_saved + 1 && fleet_native_saved_key == "ui_scale_ship_label"
                && std::get<double>(fleet_native_saved_any) == 1.65,
            "the first label shortcut adds one step to the rendered HUD size and saves the custom size");
    ui_scale_hud_factor = .5f;
    ShipLabelScaleFrame();
    Require(nameplate_at_size(.75f * 1.65f), "the shortcut-established custom size ignores later HUD changes");
    setting = 0.0f;
    ShipLabelScaleFrame();
    Require(nameplate_at_size(.5f) && UiScaleNear(label_root.transform.scale, native_scale),
            "returning to Follow HUD restores the authored scale in place");
    AdjustUiShipLabelScale(false);
    Require(UiScaleNear(setting, .5f / .75f - .05f) && nameplate_at_size(.5f - .75f * .05f)
                && fleet_native_save_calls == label_saved + 2,
            "the reverse shortcut also starts its custom size at the current HUD size");
    Config::Get().graphics.ui_scale_step = label_step;
    setting                              = 1.5f;
    ShipLabelScaleFrame();
    Require(nameplate_at_size(.75f * 1.5f), "the entire nameplate can use an explicit size relative to native UI");

    const auto writes_before_menu = label_root.transform.writes;
    ui_scale_menu_factor          = 1.8f;
    ShipLabelScaleFrame();
    Require(label_root.transform.writes == writes_before_menu && nameplate_at_size(.75f * 1.5f),
            "menu-only scale changes leave the nameplate's size and transform unchanged");
    ui_scale_hud_factor = 1.2f;
    ShipLabelScaleFrame();
    Require(nameplate_at_size(.75f * 1.5f) && UiScaleNear(triangle.scale, {2, 3, 4}),
            "HUD changes leave rendered nameplate size constant and never scale the ship triangle");

    setting = .5f;
    ShipLabelScaleFrame();
    Require(nameplate_at_size(.75f * .5f) && inner_root.transform.writes == 0 && mission_marker.transform.writes == 0
                && UiScaleNear(inner_root.transform.scale, {1, 1, 1})
                && UiScaleNear(mission_marker.transform.scale, {3, 2, 1}),
            "a ship label edit resizes the four nameplate parts while preserving the widget and mission marker");
    visual_throws = true;
    setting       = .6f;
    ShipLabelScaleFrame();
    visual_throws = false;
    Require(ship_label_scales.size() == 1 && nameplate_at_size(.75f * .5f),
            "an unavailable Unity liveness observation preserves the nameplate's original scale");
    label_root.transform.fail_read = true;
    ReleaseShipLabelScale(label_widget);
    Require(ship_label_scales.empty() && ship_label_restores.size() == 1 && nameplate_at_size(.75f * .5f),
            "a failed unbind restore retains the nameplate's original scale");
    setting = .8f;
    ShipLabelScaleFrame();
    Require(nameplate_at_size(.75f * .5f), "a pending restore does not apply new scale settings");
    label_root.transform.fail_read = false;
    BindShipLabelScale(label_widget);
    Require(ship_label_restores.empty() && nameplate_at_size(.75f * .8f),
            "a rebind after a failed restore sizes from the original nameplate");

    label_root.transform.fail_read = true;
    ReleaseShipLabelScale(label_widget);
    label_root.transform.scale.x   = native_scale.x;
    label_root.transform.fail_read = false;
    BindShipLabelScale(label_widget);
    Require(nameplate_at_size(.75f * .8f), "reusing the same multiplier still sizes an axis reauthored during pooling");

    visual_throws = true;
    ReleaseShipLabelScale(label_widget);
    BindShipLabelScale(label_widget);
    setting = .9f;
    ShipLabelScaleFrame();
    Require(nameplate_at_size(.75f * .8f), "a rebind with unavailable observations preserves the current scale");
    visual_throws = false;
    setting       = 1.1f;
    ShipLabelScaleFrame();
    Require(ship_label_restores.empty() && nameplate_at_size(.75f * 1.1f),
            "a delayed rebind of the same plate uses its original scale");

    label_root.transform.fail_read = true;
    ReleaseShipLabelScale(label_widget);
    label_root.transform.fail_read = false;
    setting                        = 0.0f;
    BindShipLabelScale(label_widget);
    Require(ship_label_restores.empty() && UiScaleNear(label_root.transform.scale, native_scale),
            "Follow HUD restores a pooled plate on rebind before the next sweep");
    ShipLabelScaleFrame();
    setting = 1.1f;
    ShipLabelScaleFrame();

    UiScaleRectObject replacement_plate{{{&rect_transform_class.klass}, native_scale}, inner_transform};
    label_root.transform.fail_read = true;
    ReleaseShipLabelScale(label_widget);
    for (auto& part : parts)
      part.parent = reinterpret_cast<unity::Transform*>(&replacement_plate);
    BindShipLabelScale(label_widget);
    Require(ship_label_restores.size() == 1 && nameplate_at_size(.75f * 1.1f),
            "the replacement plate scales while the old plate waits for restoration");
    label_root.transform.fail_read = false;
    setting                        = 1.2f;
    ShipLabelScaleFrame();
    Require(ship_label_restores.empty() && UiScaleNear(label_root.transform.scale, native_scale)
                && nameplate_at_size(.75f * 1.2f),
            "restoring the old plate preserves live resizing of the replacement");
    ReleaseShipLabelScale(label_widget);
    Require(UiScaleNear(replacement_plate.transform.scale, native_scale) && ship_label_scales.empty()
                && warp_roots.size() == roots,
            "releasing the fleet restores the authored nameplate root and releases weak handles");

    visual_throws = true;
    BindShipLabelScale(label_widget);
    ReleaseShipLabelScale(label_widget);
    visual_throws = false;
    setting       = 1.25f;
    ShipLabelScaleFrame();
    Require(ship_label_scales.empty() && ship_label_restores.empty() && warp_roots.size() == roots
                && UiScaleNear(replacement_plate.transform.scale, native_scale),
            "releasing an unobserved binding cancels deferred discovery");
    setting                    = previous_setting;
    ui_scale_native_factor     = previous_native;
    ui_scale_hud_factor        = previous_hud;
    ui_scale_menu_factor       = previous_menu;
    ship_label_scale_installed = false;
    ResetShipLabelScales();
  }

  tow_runtime_invoke_override          = invoke_before;

  RescaleLoadedShips(std::numeric_limits<float>::min(), std::numeric_limits<float>::max());
  Require(model.writes == writes, "overflowed multiplier ratio cannot write infinite model transforms");

  Il2CppObject ship{}, resource{};
  void*        returned_resource = nullptr;
  int          asset_calls       = 0;
  const auto   asset_original    = [&](auto* source, float* scale, void** asset) {
    ++asset_calls;
    Require(source == reinterpret_cast<il2cpp::Object*>(&ship) && asset == &returned_resource,
            "asset hook preserves its native receiver and resource output");
    if (scale)
      *scale = 4.0f;
    *asset = &resource;
    return true;
  };
  Config::Get().graphics.ui_scale_ship = 3.0f;
  float native_scale                   = 0;
  Require(SystemViewShip_TryGetShipAssetBundleResource_Hook(asset_original, reinterpret_cast<il2cpp::Object*>(&ship),
                                                            &native_scale, &returned_resource)
              && native_scale == 12 && asset_calls == 1 && returned_resource == &resource,
          "newly loaded model multiplies the original native asset scale exactly once");
  Config::Get().graphics.ui_scale_ship = 0;
  SystemViewShip_TryGetShipAssetBundleResource_Hook(asset_original, reinterpret_cast<il2cpp::Object*>(&ship),
                                                    &native_scale, &returned_resource);
  Require(native_scale == 4, "nonpositive ship multiplier leaves new assets native");
  native_scale             = 7;
  const auto asset_failure = [&](auto*, auto*, auto*) {
    ++asset_calls;
    return false;
  };
  Require(!SystemViewShip_TryGetShipAssetBundleResource_Hook(asset_failure, reinterpret_cast<il2cpp::Object*>(&ship),
                                                             &native_scale, &returned_resource)
              && native_scale == 7,
          "failed asset load does not modify its scale output");
  SystemViewShip_TryGetShipAssetBundleResource_Hook(asset_original, reinterpret_cast<il2cpp::Object*>(&ship), nullptr,
                                                    &returned_resource);

  UiScaleScalerObject     scaler{{&scaler_class.klass}};
  UiScaleRootCanvasObject root_canvas{{&root_canvas_class.klass}, &scaler.applied_factor};
  auto*                   live_canvas = reinterpret_cast<unity::Canvas*>(&root_canvas);
  UiScaleGameObject       root_object{{&game_object_class.klass}, nullptr, nullptr, live_canvas};
  scaler.canvas = live_canvas;
  scaler.object = reinterpret_cast<unity::GameObject*>(&root_object);
  UiScaleScreenObject screen{{&screen_class.klass}, reinterpret_cast<unity::CanvasScaler*>(&scaler)};
  int                 canvas_updates  = 0;
  const auto          canvas_original = [&](auto*) {
    ++canvas_updates;
    scaler.factor = 0.75f;
  };
  Config::Get().graphics.allow_cursor  = true;
  Config::Get().graphics.ui_scale      = 0;
  Config::Get().graphics.ui_scale_menu = 0;
  const auto dpi_reads                 = ui_scale_fixture_dpi_reads;
  const auto dpi_refreshes             = ui_scale_fixture_dpi_refreshes;
  ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
  Require(canvas_updates == 1 && scaler.writes == 1 && scaler.immediate_writes == 1 && scaler.factor == 0.75f,
          "native HUD scale is observed and applied before dependent canvas layouts");
  Require(ui_scale_fixture_dpi_reads == dpi_reads, "native HUD and menu scales need no monitor lookup");
  ui_scale_fixture_dpi            = 1.5f;
  Config::Get().graphics.ui_scale = 0.6f;
  ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
  Require(std::abs(scaler.factor - 0.9f) < 0.00001f && canvas_updates == 2,
          "shared HUD frame retains configured scale times monitor DPI after original");
  Config::Get().graphics.ui_scale_menu = 0.8f;
  ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
  Require(std::abs(scaler.factor - 0.9f) < 0.00001f && UiScaleNear(ui_scale_menu_factor, 1.2f),
          "independent menu preference does not resize the shared HUD frame");
  Config::Get().graphics.ui_scale = 0;
  ui_scale_fixture_dpi            = 1.25f;
  ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
  Require(scaler.factor == 0.75f && UiScaleNear(ui_scale_menu_factor, 1.0f)
              && ui_scale_fixture_dpi_reads == dpi_reads + 3 && ui_scale_fixture_dpi_refreshes == dpi_refreshes + 1,
          "custom scales follow monitor changes with one shared read per update and a refresh on leaving native");
  Config::Get().graphics.ui_scale_menu      = 0;
  Config::Get().graphics.ui_scale_side_chat = 0.8f;
  ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
  Require(ui_scale_fixture_dpi_reads == dpi_reads + 3 && UiScaleNear(SideChatScaleFactor(), 0.6f),
          "side chat alone uses the native factor even after switching back from a custom menu scale");
  Config::Get().graphics.ui_scale_side_chat = 0;
  Config::Get().graphics.ui_scale_menu      = 0.8f;
  ui_scale_fixture_dpi                      = 1.5f;
  Config::Get().graphics.ui_scale = 10;
  ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
  Require(ui_scale_fixture_dpi_refreshes == dpi_refreshes + 2,
          "returning to a custom scale refreshes DPI even if the same monitor is active");
  Require(scaler.factor == 5, "render factor upper clamp remains five");
  Config::Get().graphics.ui_scale = -1;
  ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
  Require(scaler.factor == 0.1f, "render factor lower clamp remains one tenth");
  Config::Get().graphics.ui_scale = std::numeric_limits<float>::quiet_NaN();
  ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
  Require(scaler.factor == 1, "NaN render factor keeps frozen fallback to one");
#if _WIN32
  Config::Get().graphics.allow_cursor = false;
  ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
  Require(ui_scale_fixture_cursor_sets == 1, "cursor restoration remains scoped to disabled native cursor changes");
#endif

  Require(UiScaleRenderFactor(0, .75f, 1.5f) == .75f && UiScaleRenderFactor(10, .75f, 1.5f) == 5
              && UiScaleRenderFactor(-1, .75f, 1.5f) == .1f
              && UiScaleRenderFactor(std::numeric_limits<float>::quiet_NaN(), .75f, 1.5f) == 1,
          "native scaling, render limits and invalid-number fallback remain shared by both preferences");
  {
    UiScaleRectObject root{{{&rect_transform_class.klass}}}, dock{{{&rect_transform_class.klass}}},
        main_frame{{{&rect_transform_class.klass}}};
    root.bounds         = {0, 0, 1200, 900};
    root.applied_factor = &scaler.applied_factor;
    dock.parent         = reinterpret_cast<unity::Transform*>(&root);
    dock.dynamic_rect   = true;
    dock.anchor_max.x = main_frame.anchor_min.x = .4f;
    UiScaleGameObject   frame_object{{&game_object_class.klass}};
    UiScaleCanvasObject frame{{&frame_class.klass}, nullptr, reinterpret_cast<unity::Transform*>(&dock)};
    frame.object = reinterpret_cast<unity::GameObject*>(&frame_object);
    UiScaleCanvasObject main_frame_component{
        {&frame_class.klass}, nullptr, reinterpret_cast<unity::Transform*>(&main_frame)};
    main_frame_component.minimum_width = 350.0f;
    UiScaleDockResizerObject resizer{{&resizer_class.klass}};
    UiScaleDockManagerObject manager{{&frame_manager.klass},
                                     reinterpret_cast<UIFrameComponent*>(&frame),
                                     reinterpret_cast<UIFrameResizeHandler*>(&resizer),
                                     reinterpret_cast<unity::RectTransform*>(&root),
                                     &main_frame,
                                     reinterpret_cast<UIFrameComponent*>(&main_frame_component)};
    screen.frames = reinterpret_cast<UIFrameManager*>(&manager);

    auto&      settings    = Config::Get().graphics;
    const auto before_hud  = settings.ui_scale;
    const auto before_menu = settings.ui_scale_menu;
    const auto before_dpi  = ui_scale_fixture_dpi;
    const auto dock_rect   = reinterpret_cast<unity::RectTransform*>(&dock);
    const auto update      = [&] {
      ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
    };
    const auto scale_hud = [&](float value) {
      settings.ui_scale = value;
      update();
    };
    const auto has_width = [&](float logical, float physical) {
      const auto observed = UiScaleBounds(dock_rect, nullptr).width;
      return UiScaleNear(observed, logical) && UiScaleNear(observed * scaler.applied_factor, physical)
             && UiScaleNear(dock.anchor_max.x, main_frame.anchor_min.x);
    };

    ui_scale_fixture_dpi = 1.0f;
    scale_hud(1.0f);
    Require(has_width(480, 480), "the dock begins at its native width at 1.0");
    const auto immediate_before = scaler.immediate_writes;
    scaler.canvas               = nullptr;
    scale_hud(1.2f);
    Require(UiScaleNear(scaler.factor, 1.2f) && UiScaleNear(ui_scale_hud_factor, 1.0f)
                && scaler.immediate_writes == immediate_before && has_width(480, 480) && manager.writes == 0,
            "a scaler without a canvas stores the request and leaves applied scale and dock width alone");
    scaler.canvas      = live_canvas;
    visual_dead_object = &root_canvas.header;
    update();
    Require(scaler.immediate_writes == immediate_before, "a destroyed cached canvas also defers immediate scaling");
    visual_dead_object = nullptr;
    scaler.fail_apply  = true;
    update();
    Require(UiScaleNear(ui_scale_hud_factor, 1.0f) && has_width(480, 480) && manager.writes == 0,
            "an exception leaves applied scale and dock width alone");
    scaler.canvas         = nullptr;
    scaler.applied_factor = scaler.factor; // Unity consumes the property before the next mod update.
    update();
    Require(UiScaleNear(ui_scale_hud_factor, 1.2f) && UiScaleNear(ui_scale_menu_factor, settings.ui_scale_menu),
            "ordinary Unity scaling is observed without the scaler's cached canvas");
    update();
    scaler.canvas = live_canvas;
    scale_hud(1.3f);
    Require(UiScaleNear(scaler.factor, 1.3f) && UiScaleNear(ui_scale_hud_factor, 1.2f) && has_width(480, 576),
            "a repeated immediate failure uses the observed canvas factor rather than the newer request");
    scaler.fail_apply = false;
    scaler.skip_apply = true; // The managed method can return normally without changing Canvas.scaleFactor.
    update();
    Require(UiScaleNear(scaler.factor, 1.3f) && UiScaleNear(ui_scale_hud_factor, 1.2f) && has_width(480, 576),
            "successful immediate calls still use the observed Canvas factor when the setter skips its write");
    scaler.skip_apply        = false;
    visual_dead_object       = &scaler.header;
    const auto request_count = scaler.writes;
    const auto apply_count   = scaler.immediate_writes;
    update();
    Require(scaler.writes == request_count && scaler.immediate_writes == apply_count
                && UiScaleNear(ui_scale_hud_factor, 1.2f),
            "a destroyed scaler is skipped even while its cached canvas is live");
    visual_dead_object = nullptr;
    scale_hud(1.2f);
    Require(has_width(480, 576) && manager.writes == 1,
            "a successful retry applies HUD scale and recomputes both anchors at the same logical width");
    scale_hud(1.0f);
    Require(has_width(480, 480) && manager.writes == 2, "returning to 1.0 shrinks the dock to its starting width");
    scale_hud(1.2f);
    resizer.desired.x = 650;
    UiScaleDockResize(screen.frames, resizer.desired.x, nullptr);
    const auto drag_writes = manager.writes;
    settings.ui_scale_menu = 1.5f;
    update();
    Require(has_width(650, 780) && manager.writes == drag_writes, "menu-only scaling leaves a dragged dock alone");
    scale_hud(1.0f);
    Require(has_width(650, 650), "HUD scaling preserves a width dragged at 1.2 in logical units");
    scale_hud(2.0f);
    Require(has_width(250, 500), "native width limits still apply when HUD scaling reduces the logical root");
    scale_hud(1.0f);
    Require(has_width(650, 650), "the width chosen by dragging survives a temporary native clamp");

    visual_active            = false;
    main_frame.anchor_min.x  = 0;
    const auto hidden_writes = manager.writes;
    scale_hud(1.2f);
    Require(manager.writes == hidden_writes && main_frame.anchor_min.x == 0,
            "changing HUD scale while the dock is hidden leaves the main frame at full width");
    visual_active = true;
    UiScaleDockResize(screen.frames, UiScaleBounds(dock_rect, nullptr).width, nullptr); // Native ShowSideFrame.
    update();
    Require(has_width(650, 780), "reopening restores the dragged width using the current HUD scale");

    resizer.dragging       = true;
    const auto before_drag = manager.writes;
    scale_hud(1.0f);
    Require(manager.writes == before_drag, "a HUD change leaves both anchors to a drag that is still in progress");
    resizer.desired.x = 575;
    UiScaleDockResize(screen.frames, resizer.desired.x, nullptr);
    resizer.dragging = false;
    update();
    scale_hud(1.2f);
    Require(has_width(575, 690), "a drag that finishes after a HUD change supplies the next preferred width");

    visual_active = false;
    scale_hud(1.0f);
    visual_active = true;
    UiScaleDockResize(screen.frames, 510, nullptr);
    UiScaleChatWidthInitialized(510);
    update();
    Require(has_width(510, 510), "a configured startup width replaces an older deferred HUD resize");
    scale_hud(1.2f);
    Require(has_width(510, 612), "the next HUD change preserves the configured startup width");

    UiScaleRectObject chat_rect{{{&rect_transform_class.klass}}};
    chat_rect.parent          = reinterpret_cast<unity::Transform*>(&dock);
    chat_rect.transform.scale = {1, 1, 1};
    chat_rect.dynamic_rect    = true;
    frame_object.name         = InstantWarpString("SideFrame");
    dock.object               = frame.object;
    frame.minimum_width       = 500.0f;
    frame.preferred_width     = 1100.0f;
    UiScaleCanvasObject chat{{&canvas_class.klass},
                             InstantWarpString("MainChatScreen_Canvas"),
                             reinterpret_cast<unity::Transform*>(&chat_rect)};
    CanvasController_Show_Hook([](auto*, int32_t, bool) {}, reinterpret_cast<CanvasController*>(&chat), 0, true);
    const auto chat_size      = [&] { return chat_rect.transform.scale.x * scaler.applied_factor; };
    const auto chat_fits_dock = [&] {
      auto* chat_transform = reinterpret_cast<unity::RectTransform*>(&chat_rect);
      return UiScaleNear(UiScaleBounds(chat_transform, nullptr).width * chat_size(),
                         UiScaleBounds(dock_rect, nullptr).width * scaler.applied_factor);
    };
    settings.ui_scale_menu = settings.ui_scale;
    update();
    Require(UiScaleNear(chat_size(), 1.2f) && chat_fits_dock(), "docked chat starts at the HUD size");

    const auto before_step      = settings.ui_scale_step;
    const auto before_installed = ui_scale_installed;
    const auto chat_saves       = fleet_native_save_calls;
    settings.ui_scale_step      = .05f;
    ui_scale_installed          = true;
    screen_instance             = reinterpret_cast<ScreenManager*>(&screen);
    const auto nav_reads        = ui_scale_navigation_reads;
    AdjustUiSideChatScale(true);
    update();
    Require(UiScaleNear(settings.ui_scale_side_chat, 1.65f) && fleet_native_save_calls == chat_saves + 1
                && fleet_native_saved_key == "ui_scale_side_chat" && UiScaleNear(chat_size(), 1.2375f)
                && chat_fits_dock() && has_width(510 * 1.2375f / 1.2f, 510 * 1.2375f),
            "the first side chat step starts from the HUD size and widens the dock in the same proportion");
    Require(ui_scale_navigation_reads == nav_reads, "chat-only scaling does not rediscover the navigation overlay");
    settings.ui_scale_side_chat = 2.0f;
    update();
    Require(UiScaleNear(chat_size(), 1.5f) && chat_fits_dock() && has_width(637.5f, 765),
            "side chat scales independently even when Menu and HUD match");
    scale_hud(1.0f);
    Require(UiScaleNear(chat_size(), 1.5f) && chat_fits_dock() && has_width(765, 765),
            "a custom chat scale keeps its size and physical dock width through an independent HUD change");
    for (const auto hud : {.6f, .4f, 1.2f, 1.0f}) {
      scale_hud(hud);
      Require(UiScaleNear(chat_size(), 1.5f) && chat_fits_dock() && has_width(765 / hud, 765)
                  && UiScaleNear(frame.minimum_width * hud, 500 * .75f)
                  && UiScaleNear(frame.preferred_width * hud, 1100 * .75f),
              "large changes in HUD scale preserve custom chat size and keep native drag limits in screen units");
      UiScaleDockResize(screen.frames, 765 / hud, nullptr); // Native reopen or window sanitization.
      Require(has_width(765 / hud, 765), "native resizing uses the same custom width limits");
    }
    resizer.desired.x = 550;
    UiScaleDockResize(screen.frames, resizer.desired.x, nullptr);
    update();
    Require(UiScaleNear(chat_size(), 1.1f) && has_width(550, 550) && chat_fits_dock()
                && UiScaleNear(settings.ui_scale_side_chat, 2.0f),
            "a narrow manual resize caps displayed scale to the native minimum without changing the preference");
    resizer.desired.x = 765;
    UiScaleDockResize(screen.frames, resizer.desired.x, nullptr);
    update();
    Require(UiScaleNear(chat_size(), 1.5f) && has_width(765, 765),
            "widening the dock restores the requested chat size at the same preference");

    chat_rect.parent       = reinterpret_cast<unity::Transform*>(&root);
    settings.ui_scale_menu = 1.35f;
    CanvasController_Show_Hook([](auto*, int32_t, bool) {}, reinterpret_cast<CanvasController*>(&chat), 0, true);
    update();
    Require(UiScaleNear(chat_size(), 1.35f), "the same chat canvas follows Menu after moving to full-screen chat");
    chat_rect.parent = reinterpret_cast<unity::Transform*>(&dock);
    RefreshCanvasUiScales();
    Require(UiScaleNear(chat_size(), 1.5f) && chat_fits_dock(), "docking the canvas again restores its chat size");
    settings.ui_scale_side_chat = 1.8f;
    RefreshCanvasUiScales();
    Require(UiScaleNear(chat_size(), 1.35f) && ui_scale_scroller_refreshes.empty(),
            "docked chat scales without queuing a menu scroller refresh after a reparent without Show");
    settings.ui_scale_side_chat = 0.0f;
    settings.ui_scale_menu      = settings.ui_scale;
    update();
    Require(UiScaleNear(chat_size(), 1.0f) && UiScaleNear(chat_rect.delta, {}) && chat_fits_dock()
                && has_width(510, 510) && frame.minimum_width == 500.0f && frame.preferred_width == 1100.0f,
            "returning to Follow HUD restores the original chat geometry with both preferences equal");

    settings.ui_scale_side_chat = 2.0f;
    update();
    resizer.desired.x = 550;
    UiScaleDockResize(screen.frames, resizer.desired.x, nullptr);
    update();
    AdjustUiSideChatScale(true);
    update();
    Require(UiScaleNear(chat_size(), 1.1375f) && has_width(568.75f, 568.75f) && chat_fits_dock(),
            "increasing a narrowed side chat makes one visible step even below the old saved scale");
    AdjustUiSideChatScale(true);
    update();
    Require(UiScaleNear(chat_size(), 1.175f) && has_width(587.5f, 587.5f) && chat_fits_dock(),
            "consecutive increases keep widening a previously narrowed dock by one step");

    settings.ui_scale_side_chat = 2.0f;
    update();
    resizer.desired.x = 550;
    UiScaleDockResize(screen.frames, resizer.desired.x, nullptr);
    update();
    settings.ui_scale_side_chat = 1.96f;
    update();
    Require(UiScaleNear(chat_size(), 1.1f) && has_width(550, 550),
            "a smaller exact chat setting cannot widen a dock the player narrowed");
    AdjustUiSideChatScale(false);
    update();
    Require(UiScaleNear(chat_size(), 1.0625f) && has_width(531.25f, 531.25f) && chat_fits_dock(),
            "decreasing a width-limited side chat starts from its displayed size and cannot enlarge the dock");

    settings.ui_scale_side_chat = 0.0f;
    update();
    frame.minimum_width         = 650;
    frame.preferred_width       = 1000;
    root.bounds.width           = 1400;
    UiScaleDockResize(screen.frames, 650, nullptr);
    UiScaleChatWidthInitialized(650);
    settings.ui_scale_step      = .2f;
    settings.ui_scale_side_chat = .4f;
    update();
    Require(UiScaleNear(chat_size(), .4875f) && has_width(487.5f, 487.5f) && chat_fits_dock()
                && UiScaleNear(settings.ui_scale_side_chat, .4f),
            "compact chat fits the native preferred layout width and retains the exact saved preference");
    const auto floor_saves = fleet_native_save_calls;
    AdjustUiSideChatScale(false);
    update();
    Require(UiScaleNear(chat_size(), .4875f) && fleet_native_save_calls == floor_saves,
            "decreasing from the compact floor does not save an invisible change");
    AdjustUiSideChatScale(true);
    update();
    Require(UiScaleNear(chat_size(), .6375f) && has_width(637.5f, 637.5f) && chat_fits_dock()
                && fleet_native_save_calls == floor_saves + 1,
            "increasing from the compact floor takes a visible step and expands the dock");
    AdjustUiSideChatScale(false);
    update();
    Require(UiScaleNear(chat_size(), .4875f) && has_width(487.5f, 487.5f)
                && UiScaleNear(settings.ui_scale_side_chat, .65f),
            "a shortcut crossing the compact floor lands on the visible minimum");

    settings.ui_scale_side_chat = 1.0f / .75f;
    update();
    Require(UiScaleNear(chat_size(), 1.0f) && has_width(750, 750),
            "the fitted shortcut width can persist across custom values up to the current HUD size");
    settings.ui_scale_side_chat = 0.0f;
    update();
    Require(UiScaleNear(chat_size(), 1.0f) && has_width(650, 650),
            "Follow HUD restores the original width after a fitted shortcut even if the scale is already equal");

    root.bounds.width           = 1050;
    settings.ui_scale_side_chat = 3.0f;
    update();
    Require(UiScaleNear(chat_size(), 700.0f / 650.0f) && has_width(700, 700),
            "expanded chat fits the root-limited dock ceiling");
    const auto ceiling_saves = fleet_native_save_calls;
    AdjustUiSideChatScale(true);
    update();
    Require(UiScaleNear(chat_size(), 700.0f / 650.0f) && fleet_native_save_calls == ceiling_saves
                && UiScaleNear(settings.ui_scale_side_chat, 3.0f),
            "increasing at the ceiling retains a larger exact preference");
    root.bounds.width = 800;
    update();
    Require(UiScaleNear(chat_size(), 450.0f / 650.0f) && has_width(450, 450) && frame.minimum_width == 450,
            "a narrower window preserves the main frame's space before applying the side chat minimum");
    root.bounds.width = 550;
    update();
    AdjustUiSideChatScale(false);
    update();
    Require(has_width(200, 200) && UiScaleNear(chat_size(), .2f),
            "a cramped dock can still shrink the chat from its fitted ceiling to its visible minimum");
    settings.ui_scale_side_chat = 3.0f;
    update();
    const auto no_room_writes = manager.writes;
    root.bounds.width         = 320;
    update();
    Require(manager.writes == no_room_writes && frame.minimum_width == 650.0f && frame.preferred_width == 1000.0f,
            "a window with no side room keeps the game's original limits and avoids a paired resize");
    root.bounds.width = 1050;
    update();
    Require(UiScaleNear(chat_size(), 700.0f / 650.0f) && has_width(700, 700) && frame.minimum_width == 487.5f,
            "expanding the window restores the independent chat geometry and normal drag limit");
    settings.ui_scale_side_chat = 0.0f;
    update();

    root.bounds.width = 1600;
    UiScaleDockResize(screen.frames, 900, nullptr);
    UiScaleChatWidthInitialized(900);
    settings.ui_scale_side_chat = 2.0f;
    update();
    Require(has_width(750, 750), "the custom scale limits a previously wider dock");
    visual_active               = false;
    settings.ui_scale_side_chat = 0.0f;
    update();
    visual_active = true;
    UiScaleDockResize(screen.frames, 750, nullptr);
    update();
    Require(has_width(900, 900), "Follow HUD selected while closed restores the dock preference on reopen");

    scale_hud(.4f);
    UiScaleDockResize(screen.frames, 650, nullptr);
    UiScaleChatWidthInitialized(650);
    AdjustUiSideChatScale(true);
    update();
    Require(UiScaleNear(chat_size(), .55f) && has_width(487.5f / .4f, 487.5f),
            "the first custom shortcut at a small HUD uses the custom limits and scales the startup width once");
    ResetUiScaleState();
    Require(frame.minimum_width == 650.0f && frame.preferred_width == 1000.0f,
            "releasing the custom dock restores its native width fields while the frame is still live");
    settings.ui_scale_side_chat = 0.0f;
    screen_instance        = nullptr;
    screen.frames          = nullptr;
    settings.ui_scale_menu = before_menu;
    settings.ui_scale_step = before_step;
    ui_scale_fixture_dpi   = before_dpi;
    ui_scale_installed     = before_installed;
    ResetUiScaleState();
    scale_hud(before_hud);
  }
  const auto stretched = UiScaleViewportDelta({0, 0}, {1600, 900}, {0, 0}, {1, 1}, .5f);
  Require(UiScaleNear(stretched, {1600, 900}),
          "shrinking a stretched root expands its logical viewport instead of moving edge-anchored controls inward");
  const auto partial = UiScaleViewportDelta({-20, -40}, {1600, 900}, {.25f, .25f}, {.75f, .75f}, 2.0f);
  Require(UiScaleNear(partial, {-410, -245}), "partial anchors retain their physical viewport at larger content scale");
  for (const float pivot : {0.0f, .2f, 1.0f}) {
    const auto width = (1600 + stretched.x) * .5f;
    Require(UiScaleNear(-pivot * width, -pivot * 1600) && UiScaleNear((1 - pivot) * width, (1 - pivot) * 1600),
            "viewport compensation preserves both edges for centered and off-center pivots");
  }

  UiScaleRectObject frame{{{&rect_transform_class.klass}}}, menu_rect{{{&rect_transform_class.klass}}};
  menu_rect.transform.scale = {1, 1, 1};
  menu_rect.parent          = reinterpret_cast<unity::Transform*>(&frame);
  menu_rect.delta           = {-20, -40};
  UiScaleCanvasObject menu{
      {&canvas_class.klass}, InstantWarpString("Store_Canvas"), reinterpret_cast<unity::Transform*>(&menu_rect)};
  UiScaleCanvasObject dialog{
      {&canvas_class.klass}, InstantWarpString("RewardDialog_Canvas"), reinterpret_cast<unity::Transform*>(&menu_rect)};
  Il2CppObject        navigation_context{&warp_context_class.klass};
  UiScaleCanvasObject interaction{
      {&canvas_class.klass}, InstantWarpString("Generic_Canvas"), reinterpret_cast<unity::Transform*>(&menu_rect)};
  interaction.context = reinterpret_cast<il2cpp::Object*>(&navigation_context);
  Require(IsHudScaleCanvas(reinterpret_cast<CanvasController*>(&interaction),
                           reinterpret_cast<unity::RectTransform*>(&menu_rect), il2cpp::ToUtf8(interaction.name)),
          "the map interaction context uses HUD rendering even under a generic canvas name");
  interaction.name    = InstantWarpString("NavigationInteractionUI");
  interaction.context = nullptr;
  Require(IsHudScaleCanvas(reinterpret_cast<CanvasController*>(&interaction),
                           reinterpret_cast<unity::RectTransform*>(&menu_rect), il2cpp::ToUtf8(interaction.name)),
          "native map interaction rendering remains HUD when its transient context is cleared");
  interaction.name     = InstantWarpString("Generic_Canvas");
  ui_scale_hud_factor  = .5f;
  ui_scale_menu_factor = 1.0f;
  CanvasController_Show_Hook(
      [&](auto*, int32_t, bool) { interaction.context = reinterpret_cast<il2cpp::Object*>(&navigation_context); },
      reinterpret_cast<CanvasController*>(&interaction), 7, true);
  Require(UiScaleNear(menu_rect.transform.scale, {1, 1, 1}) && UiScaleNear(menu_rect.delta, {-20, -40}),
          "a target canvas that acquires its navigation context during Show takes the HUD scale immediately");
  ResetUiScaleState();
  UiScaleCanvasObject loading{
      {&canvas_class.klass}, InstantWarpString("Loading_Canvas"), reinterpret_cast<unity::Transform*>(&menu_rect)};
  UiScaleCanvasObject banner{
      {&canvas_class.klass}, InstantWarpString("SystemInfo_Canvas"), reinterpret_cast<unity::Transform*>(&menu_rect)};
  ui_scale_foreground[0] = reinterpret_cast<CanvasController*>(&banner);
  ui_scale_foreground[1] = reinterpret_cast<CanvasController*>(&loading);
  ui_scale_foreground[2] = reinterpret_cast<CanvasController*>(&dialog);
  for (const auto section : {SectionID::Navigation_System, SectionID::Navigation_Galaxy, SectionID::Starbase_Interior,
                             SectionID::Starbase_Exterior, SectionID::Starbase_Planetary}) {
    ui_scale_section = section;
    ui_scale_foreground_queries.clear();
    const auto foreground = UiScaleConsumerContext();
    Require(foreground.group == UiScaleGroup::Hud && foreground.canvas_id == 0,
            "loading, entry banners and passive dialogs cannot change map/station shortcut ownership");
  }
  Require(ui_scale_foreground_queries == std::vector<int32_t>{5, 2},
          "scale routing inspects modal layers without querying the loading or entry-banner layers");
  ui_scale_section = SectionID::Navigation_System;
  dialog.exclusive = true;
  auto foreground  = UiScaleConsumerContext();
  Require(foreground.group == UiScaleGroup::Menu && foreground.canvas_id == dialog.instance_id,
          "an active visible exclusive dialog owns menu scaling above the current map activity");
  dialog.active = false;
  foreground    = UiScaleConsumerContext();
  Require(foreground.group == UiScaleGroup::Hud && foreground.canvas_id == 0,
          "an inactive exclusive dialog cannot take scale shortcut ownership");
  dialog.active      = true;
  dialog.fail_active = true;
  Require(UiScaleConsumerContext().group == UiScaleGroup::None,
          "an unavailable canonical Behaviour activity observation cannot be treated as confirmed inactivity");
  dialog.fail_active = false;
  dialog.visible     = false;
  foreground         = UiScaleConsumerContext();
  Require(foreground.group == UiScaleGroup::Hud && foreground.canvas_id == 0,
          "a hidden exclusive dialog cannot take scale shortcut ownership");
  dialog.visible       = true;
  dialog.in_transition = true;
  Require(UiScaleConsumerContext().group == UiScaleGroup::None,
          "a transitioning exclusive dialog declines shortcut ownership until its input state is stable");
  dialog.in_transition = false;
  UiScaleCanvasObject error{
      {&canvas_class.klass}, InstantWarpString("Error_Canvas"), reinterpret_cast<unity::Transform*>(&menu_rect)};
  error.exclusive        = true;
  error.instance_id      = 303;
  ui_scale_foreground[5] = reinterpret_cast<CanvasController*>(&error);
  ui_scale_foreground_queries.clear();
  foreground = UiScaleConsumerContext();
  Require(foreground.group == UiScaleGroup::Menu && foreground.canvas_id == error.instance_id
              && ui_scale_foreground_queries == std::vector<int32_t>{5},
          "an exclusive error modal takes precedence over an exclusive dialog");
  ui_scale_foreground[5] = nullptr;
  dialog.exclusive       = false;
  menu.name              = InstantWarpString("ShipManagement_Canvas");
  ui_scale_section       = SectionID::ShipManagement_Details;
  ui_scale_foreground[0] = reinterpret_cast<CanvasController*>(&menu);
  ui_scale_foreground_queries.clear();
  foreground = UiScaleConsumerContext();
  Require(!IsHudScaleCanvas(reinterpret_cast<CanvasController*>(&menu),
                            reinterpret_cast<unity::RectTransform*>(&menu_rect), il2cpp::ToUtf8(menu.name))
              && foreground.group == UiScaleGroup::Menu && foreground.canvas_id == 0,
          "Ship Management remains a menu while passive notifications are visible");
  ui_scale_section = SectionID::GameSettings;
  Require(UiScaleConsumerContext().group == UiScaleGroup::Menu,
          "Settings keeps menu shortcut ownership independently of permanent canvases");
  ui_scale_section          = SectionID::Navigation_System;
  ui_scale_section_changing = true;
  ui_scale_foreground_queries.clear();
  Require(UiScaleConsumerContext().group == UiScaleGroup::None && ui_scale_foreground_queries.empty(),
          "a section transition cannot choose a shortcut target from outgoing canvases");
  ui_scale_section_changing = false;
  ui_scale_section          = SectionID::AppInit;
  Require(UiScaleConsumerContext().group == UiScaleGroup::None && ui_scale_foreground_queries.empty(),
          "startup has no activity scale target");
  ui_scale_section            = SectionID::Navigation_System;
  ui_scale_foreground_failure = 5;
  Require(UiScaleConsumerContext().group == UiScaleGroup::None
              && ui_scale_foreground_queries == std::vector<int32_t>{5},
          "an unavailable error-layer observation cannot be treated as a confirmed empty layer");
  ui_scale_foreground_queries.clear();
  ui_scale_foreground_failure = 2;
  Require(UiScaleConsumerContext().group == UiScaleGroup::None
              && ui_scale_foreground_queries == std::vector<int32_t>{5, 2},
          "an unavailable dialog-layer observation cannot be treated as a confirmed empty layer");
  ui_scale_foreground_failure = -1;
  ui_scale_foreground.fill(nullptr);
  ui_scale_foreground_queries.clear();
  Require(warp_roots.size() == roots, "foreground observation retains no game objects after returning a value target");
  CanvasUiScaleState state;
  state.owner     = il2cpp::GcHandle::Strong(&menu.header);
  state.transform = il2cpp::GcHandle::Strong(&menu_rect.transform.header);
  ui_scale_canvases.push_back(std::move(state));
  ui_scale_hud_factor  = .5f;
  ui_scale_menu_factor = 1.0f;
  menu.visible                   = false;
  const auto reads_before_hidden = warp_root_reads;
  const auto alive_before_hidden = visual_calls;
  RefreshCanvasUiScales();
  Require(warp_root_reads == reads_before_hidden + 3 && visual_calls == alive_before_hidden + 3,
          "hidden menus validate both handles for retirement and only the owner again for visibility");
  menu.visible = true;
  ApplyCanvasUiScale(ui_scale_canvases.back());
  Require(UiScaleNear(menu_rect.transform.scale, {2, 2, 2}) && UiScaleNear(menu_rect.delta, {-810, -470}),
          "a menu restores its independent content size while preserving the native viewport extent");
  const auto layout_writes = menu_rect.transform.writes + menu_rect.delta_writes;
  ApplyCanvasUiScale(ui_scale_canvases.back());
  Require(menu_rect.transform.writes + menu_rect.delta_writes == layout_writes,
          "repeated layout refreshes neither accumulate scaling nor rewrite unchanged geometry");
  menu_rect.delta.x = -10;
  ApplyCanvasUiScale(ui_scale_canvases.back());
  Require(UiScaleNear(ui_scale_canvases.back().native_delta, {-10, -40}) && UiScaleNear(menu_rect.delta, {-805, -470}),
          "a native horizontal layout change does not rebase the untouched vertical axis to its compensated value");
  menu_rect.delta.x = -20;
  ApplyCanvasUiScale(ui_scale_canvases.back());
  ui_scale_menu_factor = .75f;
  ApplyCanvasUiScale(ui_scale_canvases.back());
  Require(UiScaleNear(menu_rect.transform.scale.x, 1.5f)
              && UiScaleNear((1600 + menu_rect.delta.x) * menu_rect.transform.scale.x, 1580),
          "live menu changes derive from the native baseline and retain screen-edge geometry");
  ui_scale_menu_factor = ui_scale_hud_factor;
  ApplyCanvasUiScale(ui_scale_canvases.back());
  Require(UiScaleNear(menu_rect.transform.scale, {1, 1, 1}) && UiScaleNear(menu_rect.delta, {-20, -40}),
          "matching menu and HUD scales restores the native transform and offsets");

  UiScaleRectObject card_rect{{{&rect_transform_class.klass}}};
  card_rect.parent          = reinterpret_cast<unity::Transform*>(&menu_rect);
  card_rect.transform.scale = {};
  UiScaleCanvasObject card{{&canvas_class.klass},
                           InstantWarpString("ObjectViewerTemplate_Canvas"),
                           reinterpret_cast<unity::Transform*>(&card_rect)};
  auto*               card_canvas = reinterpret_cast<CanvasController*>(&card);
  int                 shows       = 0;
  const auto          show_card   = [&](auto* receiver, int32_t entry, bool instant) {
    ++shows;
    Require(receiver == card_canvas && entry == 7 && instant, "target card forwards native Show arguments");
    Require(UiScaleNear(card_rect.transform.scale, {}), "native Show sees the card's authored hidden scale");
    card_rect.transform.scale = {2, 3, 4};
  };
  CanvasController_Show_Hook(show_card, card_canvas, 7, true);
  Require(shows == 1 && UiScaleNear(card_rect.transform.scale, {2, 3, 4}) && card_rect.transform.writes == 0
              && card_rect.delta_writes == 0,
          "equal factors leave the target card's native Show geometry alone");

  ui_scale_menu_factor = 1.0f;
  RefreshCanvasUiScales();
  Require(UiScaleNear(menu_rect.transform.scale, {2, 2, 2}) && UiScaleNear(card_rect.transform.scale, {1, 1.5f, 2})
              && UiScaleNear(card_rect.transform.scale.x * menu_rect.transform.scale.x * ui_scale_hud_factor, 1.0f),
          "the exact target card template follows the HUD even without context and under a scaled menu");
  ui_scale_hud_factor = .8f;
  RefreshCanvasUiScales();
  Require(UiScaleNear(card_rect.transform.scale.x * menu_rect.transform.scale.x * ui_scale_hud_factor, 1.6f),
          "changing HUD scale changes the nested target card's rendered scale");
  ui_scale_menu_factor = ui_scale_hud_factor;
  RefreshCanvasUiScales();
  Require(UiScaleNear(card_rect.transform.scale, {2, 3, 4}) && UiScaleNear(card_rect.delta, {}),
          "restoring equal factors releases the target card's geometry back to native Show");
  ResetUiScaleState();
  Require(warp_roots.size() == roots, "layout reset releases both observed canvas handles");

  {
    auto&      graphics     = Config::Get().graphics;
    const auto previous     = graphics;
    const auto previous_dpi = ui_scale_fixture_dpi;
    ui_scale_fixture_dpi    = 1.0f;
    graphics.ui_scale       = .5f;
    graphics.ui_scale_menu  = .75f;
    UiScaleRectObject overlay_rect{{{&rect_transform_class.klass}}};
    overlay_rect.transform.scale = {2, 3, 4};
    overlay_rect.parent          = reinterpret_cast<unity::Transform*>(&menu_rect);
    UiScaleCanvasObject overlay{
        {&canvas_class.klass}, InstantWarpString("Generic_Canvas"), reinterpret_cast<unity::Transform*>(&overlay_rect)};
    ui_scale_entity_overlay.controller = reinterpret_cast<CanvasController*>(&overlay);

    // Only the menu goes through Show. The nameplate canvas is already live through its native owner.
    CanvasController_Show_Hook([](auto*, int32_t, bool) {}, reinterpret_cast<CanvasController*>(&menu), 0, false);
    const auto resize = [&] {
      ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
    };
    const auto menu_size  = [&] { return menu_rect.transform.scale.x * scaler.applied_factor; };
    const auto label_size = [&] { return overlay_rect.transform.scale.x * menu_size(); };

    resize();
    Require(UiScaleNear(menu_size(), .75f) && UiScaleNear(label_size(), 1.0f),
            "the live navigation entity canvas follows HUD scale without Show or a context");

    const auto section_reads = ui_scale_section_reads;
    TraceNavigationUiScale();
    Require(ui_scale_section_reads == section_reads, "disabled scale logging does not read the managed section");
    std::string trace;
    auto        logger = std::make_shared<spdlog::logger>(
        "ui-scale", std::make_shared<spdlog::sinks::callback_sink_mt>([&](const spdlog::details::log_msg& message) {
          const std::string_view line(message.payload.data(), message.payload.size());
          if (line.starts_with("[UiScale] section="))
            trace = line;
        }));
    const auto previous_logger = spdlog::default_logger();
    spdlog::set_default_logger(logger);
    graphics.ui_scale_logging = true;
    TraceNavigationUiScale();
    graphics.ui_scale_logging = false;
    spdlog::set_default_logger(previous_logger);
    Require(ui_scale_section_reads == section_reads + 1 && trace.contains("root_factor=?")
                && trace.contains("overlay_world=?") && trace.contains("hud=true ratio=0.667"),
            "scale logging preserves unavailable observations and records the overlay's assigned HUD compensation");

    graphics.ui_scale_menu = 1.25f;
    resize();
    Require(UiScaleNear(menu_size(), 1.25f) && UiScaleNear(label_size(), 1.0f),
            "a menu scale edit resizes the menu while its nested ship nameplate retains its size");
    graphics.ui_scale = .8f;
    resize();
    Require(UiScaleNear(menu_size(), 1.25f) && UiScaleNear(label_size(), 1.6f),
            "a HUD scale edit resizes the ship nameplate while the menu retains its size");

    graphics.ui_scale_menu = graphics.ui_scale;
    resize();
    Require(UiScaleNear(overlay_rect.transform.scale, {2, 3, 4}) && UiScaleNear(overlay_rect.delta, {}),
            "equal HUD and menu scales restore the navigation overlay's authored geometry");
    ui_scale_entity_overlay.controller = nullptr;
    graphics                           = previous;
    ui_scale_fixture_dpi               = previous_dpi;
    ResetUiScaleState();
    Require(warp_roots.size() == roots, "layout reset releases the discovered entity canvas handles");
  }

  for (const bool matching_scales : {false, true}) {
    UiScaleRectObject overlay_rect{{{&rect_transform_class.klass}}}, hidden_menu_rect{{{&rect_transform_class.klass}}};
    overlay_rect.parent              = reinterpret_cast<unity::Transform*>(&frame);
    overlay_rect.transform.scale     = {1, 1, 1};
    overlay_rect.delta               = {-10, -20};
    hidden_menu_rect.parent          = overlay_rect.parent;
    hidden_menu_rect.transform.scale = {1, 1, 1};
    UiScaleCanvasObject overlay{{&canvas_class.klass},
                                InstantWarpString("Generic_Canvas"),
                                reinterpret_cast<unity::Transform*>(&overlay_rect),
                                false};
    UiScaleCanvasObject hidden_menu{{&canvas_class.klass},
                                    InstantWarpString("Store_Canvas"),
                                    reinterpret_cast<unity::Transform*>(&hidden_menu_rect),
                                    false};
    auto*               overlay_controller = reinterpret_cast<CanvasController*>(&overlay);
    const auto          show               = [](auto*, int32_t, bool) {};

    ui_scale_hud_factor  = .7f;
    ui_scale_menu_factor = .9f;
    CanvasController_Show_Hook(show, overlay_controller, 0, true);
    const auto name_reads = ui_scale_canvas_name_reads;
    TrackCanvasUiScale(overlay_controller);
    Require(ui_scale_canvas_name_reads == name_reads + 1, "canvas classification reads the managed name once");
    CanvasController_Show_Hook(show, reinterpret_cast<CanvasController*>(&hidden_menu), 0, true);
    Require(UiScaleNear(overlay_rect.transform.scale.x, .9f / .7f) && !UiScaleNear(overlay_rect.delta, {-10, -20}),
            "a generic Show before navigation ownership can apply the menu scale to a new overlay");
    const auto menu_writes = hidden_menu_rect.transform.writes + hidden_menu_rect.delta_writes;

    ui_scale_entity_overlay.controller = overlay_controller;
    if (matching_scales)
      ui_scale_menu_factor = ui_scale_hud_factor;
    RefreshCanvasUiScales();
    Require(!overlay.visible && UiScaleNear(overlay_rect.transform.scale, {1, 1, 1})
                && UiScaleNear(overlay_rect.delta, {-10, -20}),
            "the published navigation overlay restores HUD geometry even while the controller reports hidden");
    Require(hidden_menu_rect.transform.writes + hidden_menu_rect.delta_writes == menu_writes,
            "a hidden ordinary menu is not refreshed with the navigation overlay");

    const auto overlay_writes = overlay_rect.transform.writes + overlay_rect.delta_writes;
    RefreshCanvasUiScales();
    Require(overlay_rect.transform.writes + overlay_rect.delta_writes == overlay_writes,
            "the navigation overlay keeps its geometry on later refreshes");
    if (!matching_scales) {
      overlay_rect.parent = reinterpret_cast<unity::Transform*>(&hidden_menu_rect);
      RefreshCanvasUiScales();
      Require(
          ui_scale_canvases.back().owner.Get() == &overlay.header
              && UiScaleNear(overlay_rect.transform.scale.x * hidden_menu_rect.transform.scale.x, 1.0f),
          "reparenting without Show keeps a navigation overlay after its scaled parent and cancels inherited scale");
      overlay_rect.parent = reinterpret_cast<unity::Transform*>(&frame);
      RefreshCanvasUiScales();
      Require(UiScaleNear(overlay_rect.transform.scale, {1, 1, 1}) && UiScaleNear(overlay_rect.delta, {-10, -20}),
              "leaving a scaled parent restores the navigation overlay without a new Show");
    }

    ui_scale_entity_overlay.controller = nullptr;
    visual_dead_object                 = &hidden_menu_rect.transform.header;
    RefreshCanvasUiScales();
    visual_dead_object = nullptr;
    Require(ui_scale_canvases.size() == 1 && ui_scale_canvases.front().owner.Get() == overlay_controller,
            "a destroyed transform still retires its hidden menu");
    ResetUiScaleState();
    Require(warp_roots.size() == roots, "layout reset releases the overlay and hidden menu handles");
  }

  const auto opening_graphics = Config::Get().graphics;
  const auto opening_dpi      = ui_scale_fixture_dpi;
  ui_scale_fixture_dpi        = 1.0f;
  for (const bool instant : {false, true}) {
    UiScaleRectObject opening_frame{{{&rect_transform_class.klass}}}, opening_rect{{{&rect_transform_class.klass}}};
    opening_frame.applied_factor = &scaler.applied_factor;
    opening_rect.dynamic_rect    = true;
    opening_rect.transform.scale = {1, 1, 1};
    opening_rect.parent          = reinterpret_cast<unity::Transform*>(&opening_frame);
    UiScaleCanvasObject opening{{&canvas_class.klass},
                                InstantWarpString("OfficerAssignment_Canvas"),
                                reinterpret_cast<unity::Transform*>(&opening_rect),
                                false};
    auto*               canvas           = reinterpret_cast<CanvasController*>(&opening);
    Config::Get().graphics.ui_scale      = 1.0f;
    Config::Get().graphics.ui_scale_menu = 1.08f;
    ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
    int        opening_calls = 0, measured_columns = 0;
    float      measured_width   = 0;
    const auto opening_original = [&](auto* receiver, int32_t entry, bool requested_instant) {
      ++opening_calls;
      Require(receiver == canvas && entry == 9 && requested_instant == instant,
              "first-open and reopen preserve native Show arguments");
      Require(!opening.visible, "native Show can return before the visibility transition is evaluated");
      // AboutToShow can generate the native grid from its local viewport before Show returns.
      measured_width   = UiScaleBounds(reinterpret_cast<unity::RectTransform*>(&opening_rect), nullptr).width;
      measured_columns = std::max(1, int(std::floor(measured_width / 160.0f)));
    };
    const auto check_displayed_grid = [&] {
      const auto rect            = UiScaleBounds(reinterpret_cast<unity::RectTransform*>(&opening_rect), nullptr);
      const auto pixels_per_unit = opening_rect.transform.scale.x * scaler.applied_factor;
      Require(std::abs(rect.width * pixels_per_unit - 1600.0f) < .001f,
              "the independently sized viewport still reaches both physical screen edges");
      const auto offset = (measured_width - measured_columns * 160.0f) / 2;
      Require((offset + measured_columns * 160.0f) * pixels_per_unit <= 1600.001f,
              "the row measured during Show fits its rightmost whole card inside the displayed viewport");
      const auto displayed_center = (offset + (measured_columns - .5f) * 160.0f) * pixels_per_unit;
      const auto selected_column  = int(std::floor((displayed_center / pixels_per_unit - offset) / 160.0f));
      Require(selected_column == measured_columns - 1, "displayed card centers retain their logical hit coordinates");
    };
    CanvasController_Show_Hook(opening_original, canvas, 9, instant);
    Require(!opening.visible && measured_columns == 9,
            "first opening measures the independent menu viewport before native late visibility");
    check_displayed_grid();
    const auto first_frame_writes = opening_rect.transform.writes + opening_rect.delta_writes;
    ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
    opening.visible = true;
    check_displayed_grid();
    ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
    Require(opening_rect.transform.writes + opening_rect.delta_writes == first_frame_writes,
            "the next visible refresh does not produce a delayed resize");

    opening.visible                 = false;
    Config::Get().graphics.ui_scale = .5f;
    ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
    Require(opening_rect.transform.writes + opening_rect.delta_writes == first_frame_writes,
            "ordinary root refresh still leaves hidden canvases alone");
    // ScreenManager resets the root and safe area before calling CanvasController.Show on reopen.
    opening_rect.transform.scale = {1, 1, 1};
    opening_rect.delta           = {};
    CanvasController_Show_Hook(opening_original, canvas, 9, instant);
    Require(opening_calls == 2 && measured_columns == 9,
            "reopening keeps the same menu columns after HUD size changes the parent's logical viewport");
    check_displayed_grid();
    const auto native_layout_original = [&](auto* receiver, int32_t entry, bool requested_instant) {
      opening_original(receiver, entry, requested_instant);
      opening_rect.transform.scale = {1, 1, 1};
      opening_rect.delta           = {};
    };
    CanvasController_Show_Hook(native_layout_original, canvas, 9, instant);
    check_displayed_grid();
    ResetUiScaleState();
    Require(warp_roots.size() == roots, "first-open and reopen observation releases its weak handles on reset");
  }

  // Reproduces the observed purchase return: native setup rebuilds pooled cards at row zero, then restores the
  // existing bottom scroll position without emitting a change event. Exercise the real feature callbacks.
  {
    const auto invoke_before    = tow_runtime_invoke_override;
    const auto box_before       = std::exchange(extra_value_box, &ui_scale_position_box.header);
    const auto payload_before   = std::exchange(extra_value_payload, &ui_scale_position_box.value);
    tow_runtime_invoke_override = &UiScaleScrollerInvoke;
    UiScaleRectObject list_frame{{{&rect_transform_class.klass}}}, list_rect{{{&rect_transform_class.klass}}},
        viewport{{{&rect_transform_class.klass}}}, content{{{&rect_transform_class.klass}}};
    list_frame.applied_factor = &scaler.applied_factor;
    list_rect.dynamic_rect    = true;
    list_rect.transform.scale = {1, 1, 1};
    list_rect.parent          = reinterpret_cast<unity::Transform*>(&list_frame);
    viewport.bounds           = {0, 0, 1425, 1109};
    content.bounds            = {0, -4545, 1425, 4545};
    UiScaleScrollerObject smart{{&grid_class.klass}};
    smart.viewport = reinterpret_cast<unity::RectTransform*>(&viewport);
    smart.content  = reinterpret_cast<unity::RectTransform*>(&content);
    UiScaleScrollerArray children{{&component_array_class.klass}, nullptr, 1, {&smart.header}};
    UiScaleGameObject    list_object{{&game_object_class.klass},
                                     reinterpret_cast<unity::Transform*>(&list_rect),
                                     reinterpret_cast<il2cpp::ArrayObject*>(&children)};
    UiScaleCanvasObject  list_canvas{{&canvas_class.klass},
                                     InstantWarpString("ReusableList_Canvas"),
                                     reinterpret_cast<unity::Transform*>(&list_rect),
                                     false,
                                     reinterpret_cast<unity::GameObject*>(&list_object),
                                     true};
    list_canvas.state           = VisibilityState::Hidden;
    auto* list_owner            = reinterpret_cast<CanvasController*>(&list_canvas);
    smart.canvas                = list_owner;
    const auto native_list_show = [&](auto*, int32_t, bool) {
      list_canvas.requested_visible = true;
      smart.current_index = smart.first_row = 0;
      content.position.y                    = 0;
      content.position.y                    = 3435.58545f;
    };
    const auto root_pass = [&] {
      ScreenManager_UpdateCanvasRootScaleFactor_Hook(canvas_original, reinterpret_cast<ScreenManager*>(&screen));
    };
    Config::Get().graphics.ui_scale      = 1.2f;
    Config::Get().graphics.ui_scale_menu = 1.08f;
    root_pass();
    ui_scale_scroller_scans = ui_scale_position_reads = 0;
    CanvasController_Show_Hook(native_list_show, list_owner, 0, false);
    const auto shown_scale  = list_rect.transform.scale;
    const auto shown_delta  = list_rect.delta;
    const auto shown_writes = list_rect.transform.writes + list_rect.delta_writes;
    Require(smart.current_index == 0 && content.position.y > 3000 && smart.notifications == 0,
            "native preserved-position return can leave the bottom viewport with the top pooled rows");
    root_pass();
    root_pass();
    Require(ui_scale_scroller_scans == 0 && smart.notifications == 0,
            "pooled hidden state retains a requested show while recycling waits for appearance");
    list_canvas.visible = true;
    list_canvas.state   = VisibilityState::Show;
    root_pass();
    Require(ui_scale_scroller_scans == 0 && smart.notifications == 0,
            "requested show does not discover recycled rows during the native appearance transition");
    scaler.canvas             = nullptr;
    root_object.canvas        = nullptr;
    list_canvas.state         = VisibilityState::Visible;
    list_canvas.in_transition = false;
    root_pass();
    Require(smart.notifications == 0, "recycling waits for a second settled root observation");
    root_pass();
    Require(smart.notifications == 1 && smart.current_index == 7 && smart.first_row == 5
                && UiScaleNear(content.position, {0, 3435.58545f}),
            "settled native position notification still recycles rows during deferred HUD scaling");
    scaler.canvas      = live_canvas;
    root_object.canvas = live_canvas;
    Require(UiScaleNear(list_rect.transform.scale, shown_scale) && UiScaleNear(list_rect.delta, shown_delta)
                && list_rect.transform.writes + list_rect.delta_writes == shown_writes,
            "purchase recycling correction preserves already-correct independent menu geometry");
    const auto scans_done = ui_scale_scroller_scans, reads_done = ui_scale_position_reads;
    for (int pass = 0; pass < 8; ++pass)
      root_pass();
    Require(ui_scale_scroller_scans == scans_done && ui_scale_position_reads == reads_done && smart.notifications == 1,
            "completed recycling correction stops descendant scans, readiness polling and repeated notifications");

    Il2CppObject spawning{&object_class.klass};
    smart.spawning      = &spawning;
    smart.current_index = smart.first_row = 0;
    QueueCanvasUiScaleScrollerRefresh(list_owner);
    QueueCanvasUiScaleScrollerRefresh(list_owner);
    for (int pass = 0; pass < 3; ++pass)
      root_pass();
    Require(smart.notifications == 1, "duplicate refresh requests cannot notify during native lazy spawning");
    smart.spawning        = nullptr;
    viewport.bounds.width = 1415;
    root_pass();
    root_pass();
    Require(smart.notifications == 1, "stale native dimensions defer recycling until the native rebuild settles");
    smart.screen_width = 1415;
    root_pass();
    root_pass();
    Require(smart.notifications == 2 && smart.first_row == 5,
            "coalesced refreshes notify once after spawning and viewport metrics settle");

    // Bulk claims can rebuild a still-visible catalog without calling Canvas.Show or changing its geometry.
    // The fake scroller also supplies the controller's public component/parent observation for this callback.
    auto*      catalog                 = reinterpret_cast<ShopListScrollerViewController*>(&smart);
    int        native_catalog_rebuilds = 0;
    bool       native_catalog_flag     = false;
    const auto rebuild_catalog         = [&](auto* receiver, bool flag) {
      Require(receiver == catalog, "catalog rebuild preserves the original receiver");
      ++native_catalog_rebuilds;
      native_catalog_flag = flag;
      smart.current_index = smart.first_row = 0;
      content.position.y                    = 0;
      content.position.y                    = 3435.58545f;
    };
    const bool scaling_hook_before                = Config::Get().patches.uiscalehooks;
    const bool store_hook_before                  = Config::Get().patches.alliancegamesstorehooks;
    const bool store_ready_before                 = alliance_store_catalog_ready;
    const auto store_epoch_before                 = alliance_store_work.epoch;
    const bool store_pending_before               = alliance_store_work.pending;
    Config::Get().patches.uiscalehooks            = false;
    Config::Get().patches.alliancegamesstorehooks = false;
    alliance_store_catalog_ready                  = true;
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(rebuild_catalog, catalog, true);
    root_pass();
    root_pass();
    Require(native_catalog_rebuilds == 1 && native_catalog_flag && smart.notifications == 2
                && ui_scale_scroller_refreshes.empty() && alliance_store_work.epoch == store_epoch_before
                && alliance_store_work.pending == store_pending_before,
            "disabled scaling leaves shared catalog regeneration native-only without queuing either consumer");
    Config::Get().patches.uiscalehooks = true;
    native_catalog_rebuilds            = 0;
    // Keep the independently installed AT consumer disabled while exercising the scaling observer.
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(rebuild_catalog, catalog, true);
    Require(native_catalog_rebuilds == 1 && native_catalog_flag && smart.current_index == 0 && smart.notifications == 2
                && ui_scale_scroller_refreshes.size() == 1,
            "in-place catalog rebuild calls native once and schedules correction without an immediate scroll event");
    root_pass();
    Require(smart.notifications == 2, "in-place catalog correction waits for a second settled observation");
    root_pass();
    Require(smart.notifications == 3 && smart.current_index == 7 && smart.first_row == 5
                && UiScaleNear(content.position, {0, 3435.58545f}),
            "in-place rebuild restores the pooled bottom rows without consuming another claim or moving the viewport");
    Require(UiScaleNear(list_rect.transform.scale, shown_scale) && UiScaleNear(list_rect.delta, shown_delta)
                && list_rect.transform.writes + list_rect.delta_writes == shown_writes,
            "catalog correction preserves the already-correct menu geometry");
    const auto catalog_scans = ui_scale_scroller_scans, catalog_reads = ui_scale_position_reads;
    for (int pass = 0; pass < 8; ++pass)
      root_pass();
    Require(ui_scale_scroller_scans == catalog_scans && ui_scale_position_reads == catalog_reads
                && smart.notifications == 3,
            "completed in-place catalog correction stops scanning and notifying");

    smart.spawning = &spawning;
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(rebuild_catalog, catalog, false);
    for (int pass = 0; pass < 3; ++pass)
      root_pass();
    Require(native_catalog_rebuilds == 2 && !native_catalog_flag && smart.notifications == 3,
            "in-place catalog rebuild preserves the native argument and waits for lazy card spawning");
    smart.spawning = nullptr;
    root_pass();
    root_pass();
    Require(smart.notifications == 4 && smart.first_row == 5,
            "in-place catalog correction notifies once when lazy spawning settles");

    // A second rebuild can replace the descendant after the first request already discovered its old recycler.
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(rebuild_catalog, catalog, false);
    root_pass();
    UiScaleScrollerObject replacement = smart;
    replacement.notifications         = 0;
    replacement.current_index = replacement.first_row = 0;
    children.values[0]                                = &replacement.header;
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(
        [&](auto* receiver, bool flag) {
          Require(receiver == catalog && !flag, "replacement rebuild preserves the native call");
          ++native_catalog_rebuilds;
          content.position.y = 3435.58545f;
        },
        catalog, false);
    root_pass();
    root_pass();
    Require(
        smart.notifications == 4 && replacement.notifications == 1 && replacement.first_row == 5,
        "a coalesced content rebuild rediscovers and corrects the replacement recycler rather than its old instance");
    children.values[0] = &smart.header;

    // A visible faction canvas can also own an unused, uninitialized scroller and another still spawning.
    // Their lifecycle must not hold the ready catalog's restored bottom rows behind a canvas-wide barrier.
    UiScaleRectObject     dormant_content = content, spawning_content = content;
    UiScaleScrollerObject dormant = smart, spawning_sibling = smart;
    dormant.notifications = dormant.position_reads = dormant.current_index = dormant.first_row = 0;
    dormant.initialized                                                                        = false;
    dormant.content                = reinterpret_cast<unity::RectTransform*>(&dormant_content);
    spawning_sibling.notifications = spawning_sibling.position_reads = spawning_sibling.current_index =
        spawning_sibling.first_row                                   = 0;
    spawning_sibling.spawning                                        = &spawning;
    spawning_sibling.content       = reinterpret_cast<unity::RectTransform*>(&spawning_content);
    children.length                = 3;
    children.values[1]             = &dormant.header;
    children.values[2]             = &spawning_sibling.header;
    const auto multi_notifications = smart.notifications;
    const auto multi_rebuilds      = native_catalog_rebuilds;
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(rebuild_catalog, catalog, false);
    root_pass();
    Require(smart.notifications == multi_notifications,
            "each ready recycler still needs its own second settled observation");
    root_pass();
    Require(smart.notifications == multi_notifications + 1 && smart.first_row == 5 && dormant.notifications == 0
                && spawning_sibling.notifications == 0 && !ui_scale_scroller_refreshes.empty(),
            "ready catalog rows recover while uninitialized and spawning sibling recyclers remain pending");
    const auto target_reads_after_correction = smart.position_reads;
    for (int pass = 0; pass < 3; ++pass)
      root_pass();
    Require(
        smart.position_reads == target_reads_after_correction && smart.notifications == multi_notifications + 1
            && dormant.notifications == 0 && spawning_sibling.notifications == 0,
        "completed recyclers stop polling and notifying while pending siblings retain their native readiness guards");

    // A genuinely new native rebuild must invalidate even descendants completed by the previous request.
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(rebuild_catalog, catalog, false);
    root_pass();
    root_pass();
    Require(
        native_catalog_rebuilds == multi_rebuilds + 2 && smart.notifications == multi_notifications + 2
            && smart.first_row == 5 && dormant.notifications == 0 && spawning_sibling.notifications == 0,
        "a new catalog data event rediscovers and corrects the completed target once without bypassing busy siblings");
    const auto target_reads_after_rebuild = smart.position_reads;
    dormant.initialized                   = true;
    root_pass();
    Require(dormant.notifications == 0, "a newly initialized sibling starts its own settled observation instead of "
                                        "borrowing another recycler's sample");
    root_pass();
    Require(dormant.notifications == 1 && dormant.first_row == 5 && spawning_sibling.notifications == 0
                && smart.notifications == multi_notifications + 2 && smart.position_reads == target_reads_after_rebuild
                && !ui_scale_scroller_refreshes.empty(),
            "a sibling that initializes later corrects once without polling or notifying the completed catalog again");
    const auto dormant_reads_after_correction = dormant.position_reads;
    spawning_sibling.spawning                 = nullptr;
    root_pass();
    root_pass();
    Require(
        spawning_sibling.notifications == 1 && spawning_sibling.first_row == 5 && dormant.notifications == 1
            && dormant.position_reads == dormant_reads_after_correction
            && smart.notifications == multi_notifications + 2 && smart.position_reads == target_reads_after_rebuild
            && ui_scale_scroller_refreshes.empty(),
        "the final spawned sibling corrects once and retires the whole request without revisiting completed siblings");
    const auto multi_scans_done = ui_scale_scroller_scans, multi_reads_done = ui_scale_position_reads;
    for (int pass = 0; pass < 8; ++pass)
      root_pass();
    Require(ui_scale_scroller_scans == multi_scans_done && ui_scale_position_reads == multi_reads_done,
            "a completed multi-scroller request leaves no continuing discovery or readiness polling");
    Require(UiScaleNear(content.position, {0, 3435.58545f}) && UiScaleNear(dormant_content.position, content.position)
                && UiScaleNear(spawning_content.position, content.position)
                && list_rect.transform.writes + list_rect.delta_writes == shown_writes,
            "independent sibling corrections preserve every restored viewport and the existing menu geometry");

    // Closing a partially completed canvas must also retire the sibling still waiting for initialization.
    children.length     = 2;
    dormant.initialized = false;
    QueueCanvasUiScaleScrollerRefresh(list_owner);
    root_pass();
    root_pass();
    const auto partially_completed_notifications = smart.notifications;
    list_canvas.requested_visible = list_canvas.visible = false;
    list_canvas.state                                   = VisibilityState::Hidden;
    root_pass();
    dormant.initialized           = true;
    list_canvas.requested_visible = list_canvas.visible = true;
    list_canvas.state                                   = VisibilityState::Visible;
    root_pass();
    root_pass();
    Require(ui_scale_scroller_refreshes.empty() && dormant.notifications == 1
                && smart.notifications == partially_completed_notifications,
            "hiding a partially completed canvas cancels its pending sibling rather than reviving it on reopen");
    children.length    = 1;
    children.values[1] = children.values[2] = nullptr;

    // Native callbacks may close the canvas or destroy the controller before the post-native observation.
    const auto notifications_before_cancel = smart.notifications;
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(
        [&](auto* receiver, bool) {
          Require(receiver == catalog, "closing rebuild still invokes the native callback");
          ++native_catalog_rebuilds;
          list_canvas.requested_visible = false;
          list_canvas.visible           = false;
          list_canvas.state             = VisibilityState::Hidden;
        },
        catalog, false);
    root_pass();
    list_canvas.requested_visible = true;
    list_canvas.visible           = true;
    list_canvas.state             = VisibilityState::Visible;
    root_pass();
    root_pass();
    Require(smart.notifications == notifications_before_cancel && ui_scale_scroller_refreshes.empty(),
            "a canvas closed by native catalog rebuild cannot revive deferred correction after reopening");
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(
        [&](auto* receiver, bool) {
          Require(receiver == catalog, "destroying rebuild still invokes the native callback");
          ++native_catalog_rebuilds;
          visual_dead_object = &smart.header;
        },
        catalog, false);
    visual_dead_object = nullptr;
    root_pass();
    root_pass();
    Require(smart.notifications == notifications_before_cancel && ui_scale_scroller_refreshes.empty(),
            "a controller destroyed by native catalog rebuild cannot queue a later correction");
    Require(alliance_store_work.epoch == store_epoch_before && alliance_store_work.pending == store_pending_before,
            "disabled AT compatibility does not acquire catalog work while the scaling observer operates");
    Config::Get().patches.uiscalehooks            = scaling_hook_before;
    Config::Get().patches.alliancegamesstorehooks = store_hook_before;
    alliance_store_catalog_ready                  = store_ready_before;

    QueueCanvasUiScaleScrollerRefresh(list_owner);
    list_canvas.requested_visible = false;
    list_canvas.visible           = false;
    list_canvas.state             = VisibilityState::Hidden;
    root_pass();
    list_canvas.requested_visible = true;
    list_canvas.visible           = true;
    list_canvas.state             = VisibilityState::Visible;
    root_pass();
    root_pass();
    Require(smart.notifications == notifications_before_cancel,
            "hiding a canvas cancels its pending correction instead of reviving it later");
    QueueCanvasUiScaleScrollerRefresh(list_owner);
    visual_dead_object = &list_canvas.header;
    root_pass();
    visual_dead_object = nullptr;
    root_pass();
    root_pass();
    Require(smart.notifications == notifications_before_cancel, "destroyed canvas ownership cancels queued recycling");

    Config::Get().graphics.ui_scale = Config::Get().graphics.ui_scale_menu = 1.0f;
    root_pass();
    ObserveCanvasUiScale(list_owner);
    const auto before_equal_scale_rebuild = smart.notifications;
    const auto equal_scale_writes         = list_rect.transform.writes + list_rect.delta_writes;
    Config::Get().patches.uiscalehooks    = true;
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(rebuild_catalog, catalog, false);
    Require(ui_scale_scroller_refreshes.empty() && smart.current_index == 0,
            "uncompensated catalogs outside the Faction Store keep native-only rebuild behavior");

    list_canvas.name = InstantWarpString("Factions_Canvas");
    Require(!QueueCanvasUiScaleScrollerRefresh(list_owner),
            "equal scales do not schedule a generic Faction Store geometry refresh");
    ShopListScrollerViewController_RegenerateSortedBundles_Hook(rebuild_catalog, catalog, false);
    Require(ui_scale_scroller_refreshes.size() == 1 && smart.current_index == 0,
            "a Faction Store catalog rebuild queues the row correction even with equal scales");
    root_pass();
    Require(smart.notifications == before_equal_scale_rebuild, "equal scales still require two settled samples");
    root_pass();
    Require(smart.notifications == before_equal_scale_rebuild + 1 && smart.first_row == 5
                && UiScaleNear(content.position, {0, 3435.58545f})
                && list_rect.transform.writes + list_rect.delta_writes == equal_scale_writes
                && ui_scale_scroller_refreshes.empty(),
            "the Faction Store repopulates restored rows without moving or resizing the viewport");
    Config::Get().patches.uiscalehooks = scaling_hook_before;
    ResetUiScaleState();
    tow_runtime_invoke_override = invoke_before;
    extra_value_box             = box_before;
    extra_value_payload         = payload_before;
    Require(warp_roots.size() == roots, "completed and cancelled recycling work releases its weak owners");
  }
  Config::Get().graphics = opening_graphics;
  ui_scale_fixture_dpi   = opening_dpi;

  const auto saved                     = fleet_native_save_calls;
  const auto shortcut_reads            = ui_scale_fixture_dpi_reads;
  const auto shortcut_refreshes        = ui_scale_fixture_dpi_refreshes;
  ui_scale_native_factor               = 0;
  Config::Get().graphics.ui_scale      = 0;
  Config::Get().graphics.ui_scale_step = 0.2f;
  UiScaleConsumerAdjust(true, UiScaleGroup::Hud);
  Require(fleet_native_save_calls == saved && Config::Get().graphics.ui_scale == 0,
          "HUD shortcut without native-size evidence does not persist a guess");
  ui_scale_native_factor = .75f;
  UiScaleConsumerAdjust(true, UiScaleGroup::Hud);
  Require(ui_scale_fixture_dpi_reads == shortcut_reads + 1 && ui_scale_fixture_dpi_refreshes == shortcut_refreshes + 1
              && UiScaleNear(Config::Get().graphics.ui_scale, .7f) && fleet_native_save_calls == saved + 1
              && fleet_native_saved_key == "ui_scale" && Config::Get().graphics.ui_scale_menu == .8f,
          "HUD shortcut starts from native pixels divided by DPI and persists without changing menus");
  Config::Get().graphics.ui_scale = 1.95f;
  UiScaleConsumerAdjust(true, UiScaleGroup::Hud);
  Require(Config::Get().graphics.ui_scale == 2 && fleet_native_saved_key == "ui_scale"
              && std::get<double>(fleet_native_saved_any) == double(2.0f)
              && ui_scale_fixture_dpi_refreshes == shortcut_refreshes + 2,
          "HUD shortcut clamps at two and submits the canonical setting with a DPI refresh");
  Config::Get().graphics.ui_scale_ship = 19.95f;
  UiScaleConsumerAdjustShip(true);
  Require(Config::Get().graphics.ui_scale_ship == 20 && fleet_native_saved_key == "ui_scale_ship"
              && std::get<double>(fleet_native_saved_any) == double(20.0f),
          "ship shortcut retains its independent upper limit and persisted float");
  const auto capped_ship_saved  = fleet_native_save_calls;
  const auto capped_ship_writes = model.writes;
  UiScaleConsumerAdjustShip(true);
  Require(Config::Get().graphics.ui_scale_ship == 20 && fleet_native_save_calls == capped_ship_saved
              && model.writes == capped_ship_writes,
          "a ship shortcut at its upper limit neither saves nor rewrites loaded model scales");
  Config::Get().graphics.ui_scale_ship = 0.0f;
  Config::Get().graphics.ui_scale_step = 0.0f;
  UiScaleConsumerAdjustShip(true);
  Require(Config::Get().graphics.ui_scale_ship == 0.0f && fleet_native_save_calls == capped_ship_saved,
          "an ineligible ship step preserves a legacy zero setting without saving");
  Config::Get().graphics.ui_scale_step = 0.05f;
  UiScaleConsumerAdjustShip(true);
  Require(UiScaleNear(Config::Get().graphics.ui_scale_ship, 1.05f) && fleet_native_save_calls == capped_ship_saved + 1
              && fleet_native_saved_key == "ui_scale_ship",
          "ship scale up from legacy zero starts at the displayed native size");
  Config::Get().graphics.ui_scale_ship = -1.0f;
  UiScaleConsumerAdjustShip(false);
  Require(UiScaleNear(Config::Get().graphics.ui_scale_ship, 0.95f) && fleet_native_save_calls == capped_ship_saved + 2,
          "ship scale down from a negative multiplier starts at the displayed native size");
  Config::Get().graphics.ui_scale_step = 0.2f;
  const auto menu_saved                = fleet_native_save_calls;
  const auto hud_scale                 = Config::Get().graphics.ui_scale;
  ui_scale_fixture_dpi                 = 1.5f;
  ui_scale_native_factor               = 0.0f;
  Config::Get().graphics.ui_scale_menu = 0.0f;
  UiScaleConsumerAdjust(true, UiScaleGroup::Menu);
  Require(fleet_native_save_calls == menu_saved && Config::Get().graphics.ui_scale_menu == 0.0f
              && Config::Get().graphics.ui_scale == hud_scale,
          "menu shortcut without native-size evidence cannot persist a guess or change the HUD");
  ui_scale_native_factor = .75f;
  UiScaleConsumerAdjust(true, UiScaleGroup::Menu);
  Require(UiScaleNear(Config::Get().graphics.ui_scale_menu, .7f) && fleet_native_save_calls == menu_saved + 1
              && fleet_native_saved_section == "graphics" && fleet_native_saved_key == "ui_scale_menu"
              && Config::Get().graphics.ui_scale == hud_scale,
          "menu shortcut starts from native pixels divided by DPI and persists independently of the HUD");
  Config::Get().graphics.ui_scale_menu = 1.95f;
  UiScaleConsumerAdjust(true, UiScaleGroup::Menu);
  Require(Config::Get().graphics.ui_scale_menu == 2.0f && fleet_native_save_calls == menu_saved + 2
              && fleet_native_saved_key == "ui_scale_menu" && std::get<double>(fleet_native_saved_any) == double(2.0f)
              && Config::Get().graphics.ui_scale == hud_scale,
          "menu shortcut clamps at two and saves the menu identity without replacing the HUD preference");
  UiScaleConsumerAdjust(true, UiScaleGroup::None);
  Require(fleet_native_save_calls == menu_saved + 2 && Config::Get().graphics.ui_scale == hud_scale
              && Config::Get().graphics.ui_scale_menu == 2.0f,
          "an unavailable scale group cannot change or save either preference");
  const auto bounded_saved             = fleet_native_save_calls;
  Config::Get().graphics.ui_scale_step = 0.05f;
  for (const auto [initial, up] :
       {std::pair{3.25f, true}, std::pair{0.05f, false}, std::pair{2.0f, true}, std::pair{0.1f, false}}) {
    Config::Get().graphics.ui_scale_menu = initial;
    UiScaleConsumerAdjust(up, UiScaleGroup::Menu);
    Require(Config::Get().graphics.ui_scale_menu == initial && Config::Get().graphics.ui_scale == hud_scale
                && fleet_native_save_calls == bounded_saved,
            "a menu shortcut cannot reverse direction or save a no-op at the shortcut limits");
  }
  Config::Get().graphics.ui_scale = Config::Get().graphics.ui_scale_menu = 0.0f;
  for (const auto group : {UiScaleGroup::Hud, UiScaleGroup::Menu}) {
    for (const auto [native_factor, up] : {std::pair{4.875f, true}, std::pair{0.075f, false}}) {
      ui_scale_native_factor = native_factor;
      UiScaleConsumerAdjust(up, group);
      Require(Config::Get().graphics.ui_scale == 0.0f && Config::Get().graphics.ui_scale_menu == 0.0f
                  && fleet_native_save_calls == bounded_saved,
              "an ineligible native-scale step preserves both canonical native preferences without saving");
    }
  }
  ui_scale_native_factor               = 4.875f;
  Config::Get().graphics.ui_scale_step = 1e-8f;
  for (const auto group : {UiScaleGroup::Hud, UiScaleGroup::Menu}) {
    UiScaleConsumerAdjust(false, group);
    Require(Config::Get().graphics.ui_scale == 0.0f && Config::Get().graphics.ui_scale_menu == 0.0f
                && fleet_native_save_calls == bounded_saved,
            "a rounded-away inward step cannot materialize or save a bounded native-scale override");
  }
  ui_scale_native_factor = .75f;
  for (const auto step : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                          -std::numeric_limits<float>::infinity(), -0.05f}) {
    Config::Get().graphics.ui_scale_step = step;
    for (const auto initial : {0.0f, 1.2f}) {
      Config::Get().graphics.ui_scale_menu = initial;
      for (const auto up : {false, true}) {
        UiScaleConsumerAdjust(up, UiScaleGroup::Menu);
        Require(Config::Get().graphics.ui_scale_menu == initial && Config::Get().graphics.ui_scale == 0.0f
                    && fleet_native_save_calls == bounded_saved,
                "invalid loaded steps cannot corrupt Menu scale, materialize a native override or submit a save");
      }
    }
  }
  ResetUiScaleState();
  Require(warp_roots.size() == roots, "scale reset releases any managed custody retained during layout observation");
  fleet_native_widgets.clear();
}
} // namespace
