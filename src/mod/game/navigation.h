#pragma once

// System and galaxy navigation: camera zoom and pan, LOD, sections, bookmarks, course prompts.

#include "app.h"
#include "fleet.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <cmath>
#include <cstdint>

enum class ZoomLevels : int32_t {
  None   = 0,
  Near   = 1,
  Middle = 2,
  Far    = 3,
};

struct NavigationLOD : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationLOD">;

  // Writes the backing field directly; the managed setter is private.
  void SetTargetLevel(ZoomLevels level)
  { SetField<"<TargetLevel>k__BackingField">(level); }
  void UpdateLOD(ZoomLevels level)
  { Call<"UpdateLOD">(level); }
};

struct NavigationZoomEventHandler : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationZoomEventHandler">;
  NavigationLOD* Lod()
  { return Field<"_navigationLod", NavigationLOD*>(); }
  void OnZoomChanged(ZoomLevels level)
  { Call<"OnZoomChanged", void(ZoomLevels)>(level); }
  void Evaluate()
  { Call<"Evaluate">(); }
};

namespace base_label_binding
{
struct AlphaHandler : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationCanvasAlphaEventHandler">;
};
} // namespace base_label_binding

enum class NodeDepth : int32_t;

struct NavigationPan : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationPan">;

  NodeDepth nodeDepth()
  { return Field<"_nodeDepth", NodeDepth>(); }

  // A missing gate cannot become permission to move, or a missing delta an observed zero. BlockPan is static;
  // the other state belongs to this controller, and the aggregate must be Unity's actual Vector2.
  static bool FieldsAvailable()
  {
    static const bool available = [] {
      const auto* block = il2cpp::detail::ResolveField(Class::Raw(), "BlockPan", il2cpp::detail::SlotOf<bool>(), true);
      const auto* last =
          il2cpp::detail::ResolveField(Class::Raw(), "_lastDelta", il2cpp::detail::SlotOf<unity::Vector2>(), false);
      return block && last
             && il2cpp::detail::ValueClassMatches(
                 last->type, il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Vector2">::Raw(),
                 sizeof(unity::Vector2))
             && Class::HasField<"_trackingPOI", void*>() && Class::HasField<"_panningStarted", bool>()
             && Class::HasField<"_deltaScaler", float>() && Class::HasField<"_keyboardDeltaScaler", float>()
             && Class::HasField<"_farMagRadiusRatioSystemNormal", float>()
             && Class::HasField<"_farMagRadiusRatioSystemExtended", float>();
    }();
    return available;
  }

  unity::Vector2 lastDelta()
  { return Field<"_lastDelta", unity::Vector2>(); }
  void SetLastDelta(unity::Vector2 value)
  { SetField<"_lastDelta">(value); }
  float deltaScaler()
  { return Field<"_deltaScaler", float>(); }
  void SetDeltaScaler(float value)
  { SetField<"_deltaScaler">(value); }
  float keyboardDeltaScaler()
  { return Field<"_keyboardDeltaScaler", float>(); }
  void SetKeyboardDeltaScaler(float value)
  { SetField<"_keyboardDeltaScaler">(value); }
  bool panningStarted()
  { return Field<"_panningStarted", bool>(); }
  // Managed POI; only checked for null or cleared.
  void* trackingPOI()
  { return Field<"_trackingPOI", void*>(); }
  void SetTrackingPOI(void* value)
  { SetField<"_trackingPOI">(value); }

  float farMagRadiusRatioSystemNormal()
  { return Field<"_farMagRadiusRatioSystemNormal", float>(); }
  void SetFarMagRadiusRatioSystemExtended(float value)
  { SetField<"_farMagRadiusRatioSystemExtended">(value); }

  void MoveCamera(unity::Vector2 delta, bool isMomentum = false)
  { Call<"MoveCamera">(delta, isMomentum); }

  static bool BlockPan()
  { return Class::Field<"BlockPan", bool>(); }
};

enum class NodeDepth : int32_t {
  Galaxy       = 1,
  SolarSystem  = 2,
  PlanetSystem = 4,
  Starbase     = 8,
};

struct MathUtils {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.Client.Core", "MathUtils">;

  // The world point under the screen position `mouse`, as seen by `camera`.
  static unity::Vector3 GetMouseWorldPos(unity::Camera* camera, unity::Vector3 mouse)
  { return Class::Call<"GetMouseWorldPos", unity::Vector3>(camera, mouse); }
  static il2cpp::CallResult<unity::Vector3> TryGetMouseWorldPos(unity::Camera* camera, unity::Vector3 screen)
  {
    const auto method = Class::StaticMethod<unity::Vector3(unity::Camera*, unity::Vector3)>("GetMouseWorldPos");
    if (!method
        || !il2cpp::detail::ValueClassMatches(method.Info()->parameters[1], unity::Vector3Class(), sizeof(screen))
        || !il2cpp::detail::ValueClassMatches(method.Info()->return_type, unity::Vector3Class(), sizeof(screen)))
      return {};
    void*      args[]{camera, &screen};
    const auto box = il2cpp::detail::TryInvokeBoxed(method.Info(), nullptr, args);
    if (!box || !box.value || box.value->klass != unity::Vector3Class())
      return {};
    const auto value = il2cpp::detail::FromBoxed<unity::Vector3>(box.value);
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z)
               ? il2cpp::CallResult<unity::Vector3>{true, value}
               : il2cpp::CallResult<unity::Vector3>{};
  }
};

struct NavigationZoom : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationZoom">;

  float Distance()
  { return Get<"Distance", float>(); }
  il2cpp::CallResult<float> TryDistance()
  { return TryCall<"get_Distance", float>(); }
  void SetDistance(float value)
  { Set<"Distance">(value); }
  il2cpp::CallResult<void> TrySetDistance(float value)
  { return TryCall<"set_Distance", void(float)>(value); }
  float NormalizedZoom()
  { return Get<"NormalizedZoom", float>(); }
  il2cpp::CallResult<float> TryNormalizedZoom()
  { return TryCall<"get_NormalizedZoom", float>(); }

  NodeDepth depth()
  { return Field<"_depth", NodeDepth>(); }
  il2cpp::CallResult<NodeDepth> TryDepth()
  {
    static const bool available = Class::HasField<"_depth", NodeDepth>();
    return available ? il2cpp::CallResult<NodeDepth>{true, depth()} : il2cpp::CallResult<NodeDepth>{};
  }
  ZoomLevels zoomLevel()
  { return Field<"_zoomLevel", ZoomLevels>(); }
  il2cpp::CallResult<ZoomLevels> TryZoomLevel()
  {
    static const bool available = Class::HasField<"_zoomLevel", ZoomLevels>();
    return available ? il2cpp::CallResult<ZoomLevels>{true, zoomLevel()} : il2cpp::CallResult<ZoomLevels>{};
  }
  unity::Camera* sceneCamera()
  { return Field<"_sceneCamera", unity::Camera*>(); }
  il2cpp::CallResult<unity::Camera*> TrySceneCamera()
  {
    static const bool available = Class::HasField<"_sceneCamera", unity::Camera*>();
    return available ? il2cpp::CallResult<unity::Camera*>{true, sceneCamera()} : il2cpp::CallResult<unity::Camera*>{};
  }

  void SetZoomtotal(float value)
  { SetField<"_zoomtotal">(value); }
  float minimum()
  { return Field<"_minimum", float>(); }
  il2cpp::CallResult<float> TryMinimum()
  {
    static const bool available = Class::HasField<"_minimum", float>();
    return available ? il2cpp::CallResult<float>{true, minimum()} : il2cpp::CallResult<float>{};
  }
  float maximum()
  { return Field<"_maximum", float>(); }
  il2cpp::CallResult<float> TryMaximum()
  {
    static const bool available = Class::HasField<"_maximum", float>();
    return available ? il2cpp::CallResult<float>{true, maximum()} : il2cpp::CallResult<float>{};
  }
  void SetMaximum(float value)
  { SetField<"_maximum">(value); }
  void SetZoomDelta(float value)
  { SetField<"_zoomDelta">(value); }
  float viewRadius()
  { return Field<"_viewRadius", float>(); }
  il2cpp::CallResult<float> TryViewRadius()
  {
    static const bool available = Class::HasField<"_viewRadius", float>();
    return available ? il2cpp::CallResult<float>{true, viewRadius()} : il2cpp::CallResult<float>{};
  }
  void SetLastZoomDelta(float value)
  { SetField<"_lastZoomDelta">(value); }
  void SetZoomLocation(unity::Vector2 value)
  { SetField<"_zoomLocation">(value); }
  void SetWorldPoint(unity::Vector3 value)
  { SetField<"_worldPoint">(value); }
  void SetFarRatioSystemNormal(float value)
  { SetField<"_farRatioSystemNormal">(value); }
  float farRatioSystemNormal()
  { return Field<"_farRatioSystemNormal", float>(); }
  void SetFarRatioSystemExtended(float value)
  { SetField<"_farRatioSystemExtended">(value); }
  float farRatioSystemExtended()
  { return Field<"_farRatioSystemExtended", float>(); }

  void ZoomCameraAtWorldPoint()
  { Call<"ZoomCameraAtWorldPoint">(); }
  static bool ZoomInputFieldsAvailable()
  {
    static const bool available =
        Class::HasField<"_zoomLocation", unity::Vector2>() && Class::HasField<"_zoomDelta", float>()
        && Class::HasField<"_lastZoomDelta", float>() && Class::HasField<"_worldPoint", unity::Vector3>();
    return available;
  }
  static bool RangeFieldsAvailable()
  {
    static const bool available = Class::HasField<"_farRatioSystemNormal", float>()
                                  && Class::HasField<"_farRatioSystemExtended", float>()
                                  && Class::HasField<"_maximum", float>() && Class::HasField<"_zoomtotal", float>();
    return available;
  }
};

struct NavigationFleetWidget : Widget<FleetDeployedData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationFleetWidget">;

  NavigationLOD* lod()
  { return Field<"_lod", NavigationLOD*>(); }
  unity::GameObject* widgetInnerParentObject()
  { return Field<"_widgetInnerParentObject", unity::GameObject*>(); }
  unity::TextMeshProUGUI* fleetNameUIText()
  { return Field<"_fleetNameUIText", unity::TextMeshProUGUI*>(); }
  unity::TextMeshProUGUI* specialHostileNameUIText()
  { return Field<"_specialHostileNameUIText", unity::TextMeshProUGUI*>(); }
  unity::TextMeshProUGUI* fleetLevelUIText()
  { return Field<"_fleetLevelUIText", unity::TextMeshProUGUI*>(); }
  il2cpp::CallResult<TextLocalizer*> TryFleetLevel()
  {
    static const bool available = Class::HasField<"_fleetLevel", TextLocalizer*>();
    return available ? il2cpp::CallResult<TextLocalizer*>{true, Field<"_fleetLevel", TextLocalizer*>()}
                     : il2cpp::CallResult<TextLocalizer*>{};
  }
};

// Player station labels; Alliance Starbases have a different widget/model.
struct NavigationStarbaseWidget : Widget<discovery_tow_binding::Starbase> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationStarbaseWidget">;

  NavigationLOD* lod()
  { return Field<"_navigationLod", NavigationLOD*>(); }
  // The root canvas's authored dependencies identify its zoom visibility gate. The handler's optional LOD
  // reference may be absent or belong to another component, so it cannot establish label ownership.
  il2cpp::CallResult<NavigationZoomEventHandler*> TryZoomVisibilityHandler()
  {
    using Alpha                 = base_label_binding::AlphaHandler;
    static const bool available = Class::HasField<"_group", il2cpp::Object*>()
                                  && Alpha::Class::HasField<"_canvasGroup", il2cpp::Object*>()
                                  && Alpha::Class::HasField<"handlers", il2cpp::Object*>();
    if (!available)
      return {};
    auto group = il2cpp::GcHandle::Strong(Field<"_group", il2cpp::Object*>());
    if (!group)
      return {};
    const auto observed_go = group.Get<il2cpp::Object>()->TryCall<"get_gameObject", unity::GameObject*>();
    auto       go = observed_go && observed_go.value ? il2cpp::GcHandle::Strong(observed_go.value) : il2cpp::GcHandle{};
    auto*      reflected = Alpha::Class::TypeObject();
    auto       type      = il2cpp::GcHandle::Strong(reflected ? &reflected->object : nullptr);
    if (!go || !type)
      return {};
    const auto observed = go.Get<unity::GameObject>()->TryCall<"GetComponentInParent", Alpha*>(
        reinterpret_cast<Il2CppReflectionType*>(type.Get()), true);
    auto alpha = observed && observed.value ? il2cpp::GcHandle::Strong(observed.value) : il2cpp::GcHandle{};
    if (!alpha || alpha.Get<Alpha>()->Field<"_canvasGroup", il2cpp::Object*>() != group.Get())
      return {};
    auto       dependencies = il2cpp::GcHandle::Strong(alpha.Get<Alpha>()->Field<"handlers", il2cpp::Object*>());
    const auto array        = dependencies ? il2cpp::TryReferenceArray<il2cpp::Object*>(dependencies.Get())
                                           : il2cpp::CallResult<il2cpp::Array<il2cpp::Object*>*>{};
    if (!array || !array.value)
      return {};
    NavigationZoomEventHandler* result = nullptr;
    for (size_t i = 0; i < array.value->size(); ++i) {
      auto  dependency = il2cpp::GcHandle::Strong((*array.value)[i]);
      auto* zoom       = dependency ? dependency.Get<il2cpp::Object>()->As<NavigationZoomEventHandler>() : nullptr;
      if (!zoom)
        continue;
      if (result && result != zoom)
        return {}; // An ambiguous graph is not authority to alter either gate.
      result = zoom;
    }
    return {true, result};
  }
};

struct NavigationTransitionAnimator : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationTransitionAnimator">;
  il2cpp::CallResult<unity::Vector3> TryWorldToDepth(unity::Vector3 position, int32_t depth)
  {
    static const auto* method = [] {
      const auto* candidate = il2cpp::detail::MethodCall<unity::Vector3(unity::Vector3, int32_t)>::Resolve(
          Class::Raw(), "WorldToDepth", false);
      if (candidate
          && (!il2cpp::detail::ValueClassMatches(candidate->parameters[0], unity::Vector3Class(),
                                                 sizeof(unity::Vector3))
              || !il2cpp::detail::ExactScalarMatches(candidate->parameters[1], IL2CPP_TYPE_I4))) {
        il2cpp::Report("[IL2CPP] NavigationTransitionAnimator.WorldToDepth requires an exact Vector3 input");
        return static_cast<const MethodInfo*>(nullptr);
      }
      return candidate;
    }();
    void* args[] = {&position, &depth};
    return unity::TryReadVector3(method, this, args);
  }
};
struct FleetNavigationHelper : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "FleetNavigationHelper">;
  il2cpp::CallResult<bool> TryValidateInput(int64_t fleet_id, LocaleTextContext*& message)
  {
    static const auto* method = [] {
      const auto* candidate = il2cpp::detail::MethodCall<bool(int64_t, LocaleTextContext*&)>::Resolve(
          Class::Raw(), "NavigationValidateInput", false);
      if (candidate
          && (!candidate->methodPointer
              || (candidate->has_full_generic_sharing_signature ? !candidate->invoker_method
                                                                : !candidate->virtualMethodPointer)
              || (candidate->flags & METHOD_ATTRIBUTE_VIRTUAL)
              || !il2cpp::detail::ExactScalarMatches(candidate->return_type, IL2CPP_TYPE_BOOLEAN)
              || !il2cpp::detail::ExactScalarMatches(candidate->parameters[0], IL2CPP_TYPE_I8)
              || !candidate->parameters[1]->byref
              || il2cpp_class_from_type(candidate->parameters[1]) != LocaleTextContext::Class::Raw())) {
        il2cpp::Report("[IL2CPP] FleetNavigationHelper.NavigationValidateInput signature is unavailable");
        return static_cast<const MethodInfo*>(nullptr);
      }
      return candidate;
    }();
    return il2cpp::detail::TryInvoke<bool>(method, this, fleet_id, std::ref(message));
  }
};
struct NavigationInteractionUIViewController;
struct NavigationOverlayCanvas : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationOverlayCanvas">;

  CanvasController* Controller()
  { return Get<"Controller", CanvasController*>(); }
};

struct NavigationManager : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationManager">;

  void HideInteraction()
  { Call<"HideInteraction">(); }
  il2cpp::CallResult<bool> TryObjectViewerVisible()
  { return TryCall<"get_IsObjectViewerVisible", bool()>(); }
  NavigationOverlayCanvas* EntityUICanvas()
  { return Get<"EntityUICanvas", NavigationOverlayCanvas*>(); }
  il2cpp::CallResult<NavigationInteractionUIViewController*> TryInteractionController();
  il2cpp::CallResult<NavigationTransitionAnimator*>          TryTransitionAnimator()
  {
    static const bool available = Class::HasField<"_transitionAnimator", NavigationTransitionAnimator*>();
    return available ? il2cpp::CallResult<NavigationTransitionAnimator*>{true, Field<"_transitionAnimator",
                                                                                     NavigationTransitionAnimator*>()}
                     : il2cpp::CallResult<NavigationTransitionAnimator*>{};
  }
  // Shared qualification for invocation and the manual-move intent hook.
  // Resolve metadata only: no game/engine call during hook installation.
  static il2cpp::Method MoveFleetActionMethod()
  {
    using Position            = il2cpp::Nullable<unity::Vector3>;
    static const auto* method = [] {
      const auto* candidate = il2cpp::detail::MethodCall<void(Position, int64_t, int64_t, bool)>::Resolve(
          Class::Raw(), "OnMoveFleetAction", false);
      if (candidate
          && (!candidate->methodPointer || !candidate->invoker_method || candidate->return_type->byref
              || (candidate->flags & METHOD_ATTRIBUTE_VIRTUAL)
              || !il2cpp::detail::ExactScalarMatches(candidate->parameters[1], IL2CPP_TYPE_I8)
              || !il2cpp::detail::ExactScalarMatches(candidate->parameters[2], IL2CPP_TYPE_I8)
              || !il2cpp::detail::ExactScalarMatches(candidate->parameters[3], IL2CPP_TYPE_BOOLEAN)
              || !il2cpp::detail::NullableLayoutMatches(candidate->parameters[0], unity::Vector3Class(),
                                                        sizeof(Position), alignof(Position),
                                                        offsetof(Position, has_value), offsetof(Position, value)))) {
        il2cpp::Report("[IL2CPP] NavigationManager.OnMoveFleetAction nullable layout or dispatch is unavailable");
        return static_cast<const MethodInfo*>(nullptr);
      }
      return candidate;
    }();
    return il2cpp::Method(method);
  }
  il2cpp::CallResult<void> TryMovePlanned(unity::Vector3 position, int64_t node_id, int64_t fleet_id)
  {
    using Position     = il2cpp::Nullable<unity::Vector3>;
    const auto* method = MoveFleetActionMethod().Info();
    if (!method)
      return {};
    Position   destination{true, position};
    bool       force_move = false;
    void*      args[]     = {&destination, &node_id, &fleet_id, &force_move};
    const auto observed   = il2cpp::detail::TryInvokeBoxed(method, this, args);
    return {observed.succeeded};
  }
};

// A plain MonoBehaviour with its own static Instance, not a MonoSingleton.
struct NavigationSectionManager : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationSectionManager">;

  // Named after the property, so the type needs `::` here.
  ::NavigationManager* NavigationManager()
  { return Get<"NavigationManager", ::NavigationManager*>(); }

  static NavigationSectionManager* Instance()
  { return Class::Get<"Instance", NavigationSectionManager*>(); }
  static void ChangeNavigationSection(SectionID sectionId, int64_t systemId = -1)
  { Class::Call<"ChangeNavigationSection">(sectionId, systemId); }

  // Closes whatever interaction menu is open in space before the mod acts on a fleet.
  static void HideInteraction()
  {
    auto* section = Instance();
    if (auto* navigation = section ? section->NavigationManager() : nullptr)
      navigation->HideInteraction();
  }
};

struct NavigationInteractionUIContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationInteractionUIContext">;
  float TimeToPosition()
  { return Field<"TimeToPosition", float>(); }
  il2cpp::CallResult<ITreeNode*> TryTreeNode()
  { return planned_warp_binding::Reference<"get_TreeNode", ITreeNode>(this); }
  il2cpp::CallResult<PathFinderResultData*> TryPath()
  {
    static const bool available = Class::HasField<"PathFindResult", PathFinderResultData*>();
    return available ? il2cpp::CallResult<PathFinderResultData*>{true, Field<"PathFindResult", PathFinderResultData*>()}
                     : il2cpp::CallResult<PathFinderResultData*>{};
  }
  il2cpp::CallResult<unity::Vector3> TryPosition()
  {
    static auto* field = [] {
      auto* candidate =
          il2cpp::detail::ResolveField(Class::Raw(), "Position", il2cpp::detail::SlotOf<unity::Vector3>(), false);
      if (candidate
          && ((candidate->type->attrs & FIELD_ATTRIBUTE_LITERAL)
              || !il2cpp::detail::ValueClassMatches(candidate->type, unity::Vector3Class(), sizeof(unity::Vector3)))) {
        il2cpp::Report("[IL2CPP] NavigationInteractionUIContext.Position requires an exact Vector3 field");
        return static_cast<FieldInfo*>(nullptr);
      }
      return candidate;
    }();
    return field ? il2cpp::CallResult<unity::Vector3>{true, il2cpp::detail::ReadField<unity::Vector3>(field, this)}
                 : il2cpp::CallResult<unity::Vector3>{};
  }
};

struct SetCourseWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "SetCourseWidget">;

  VisibilityController* visibilityController()
  { return Field<"_visibilityController", VisibilityController*>(); }
  SemaphoreButtonListener* joinWaveDefenseButton()
  { return Field<"_joinWaveDefenseButton", SemaphoreButtonListener*>(); }
};

struct MissionLocationWidget : Widget<NavigationInteractionUIContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "MissionLocationWidget">;

  bool IsShown()
  { return Field<"_isVisible", bool>() && isActiveAndEnabled(); }
  SemaphoreButtonListener* SetCourseButton()
  { return Get<"SetCourseButton", SemaphoreButtonListener*>(); }
};

struct NavigationInteractionUIViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "NavigationInteractionUIViewController">;

  bool IsSetCourseVisible()
  {
    auto* widget     = Field<"_setCourseWidget", SetCourseWidget*>();
    auto* visibility = widget ? widget->visibilityController() : nullptr;
    return visibility && visibility->IsShown() && widget->isActiveAndEnabled();
  }
  void OnSetCourseButtonClick()
  { Call<"OnSetCourseButtonClick">(); }
  MissionLocationWidget* MissionLocation()
  { return Field<"_missionLocationWidget", MissionLocationWidget*>(); }
  il2cpp::CallResult<NavigationInteractionUIContext*> TryContext()
  { return planned_warp_binding::Reference<"get_CanvasContext", NavigationInteractionUIContext>(this); }
  il2cpp::CallResult<FleetNavigationHelper*> TryFleetHelper()
  {
    static const bool available = Class::HasField<"_fleetNavHelper", FleetNavigationHelper*>();
    return available
               ? il2cpp::CallResult<FleetNavigationHelper*>{true, Field<"_fleetNavHelper", FleetNavigationHelper*>()}
               : il2cpp::CallResult<FleetNavigationHelper*>{};
  }
  // A saved pre-scan press must yield to a newly shown Wave join control without pressing it.
  SemaphoreButtonListener* WaveDefenseJoin()
  {
    auto* widget   = IsSetCourseVisible() ? Field<"_setCourseWidget", SetCourseWidget*>() : nullptr;
    auto* listener = widget ? widget->joinWaveDefenseButton() : nullptr;
    return listener && unity::ActiveAndEnabled(listener) ? listener : nullptr;
  }
};
inline il2cpp::CallResult<NavigationInteractionUIViewController*> NavigationManager::TryInteractionController()
{
  return planned_warp_binding::Reference<"get_NavigationInteractionUIViewController",
                                         NavigationInteractionUIViewController>(this);
}

struct PopulatedSystemData : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "PopulatedSystemData">;

  Il2CppObject* VariationCollection()
  { return Field<"<VariationCollection>k__BackingField", Il2CppObject*>(); }
};

struct PlanetViewUtils : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "PlanetViewUtils">;

  PopulatedSystemData* popData()
  { return Field<"_popData", PopulatedSystemData*>(); }

  // The planet's 2D sprite, a Component. Calling this also runs any detour on get_FlatRenderable.
  unity::Component* FlatRenderable()
  { return static_cast<unity::Component*>(Get<"FlatRenderable", Il2CppObject*>()); }
};

struct CoordinateSearchContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Bookmarks", "CoordinateSearchContext">;

  void SetDefaultXCoordinate(Il2CppString* value)
  { Set<"DefaultXCoordinate">(value); }
  void SetDefaultYCoordinate(Il2CppString* value)
  { Set<"DefaultYCoordinate">(value); }
  void SetDefaultSystemInput(Il2CppString* value)
  { Set<"DefaultSystemInput">(value); }
};

struct BookmarksManager : MonoSingleton<BookmarksManager> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Bookmarks", "BookmarksManager">;

  void ViewBookmarks()
  { Call<"ViewBookmarks">(); }

  void ViewCoordinateSearch()
  {
    auto* context = il2cpp::New<CoordinateSearchContext>();
    // The binding already reported the missing class or constructor; plain bookmarks are the next best view.
    if (!context) {
      ViewBookmarks();
      return;
    }

    auto* zero = il2cpp::NewString("0");
    context->SetDefaultXCoordinate(zero);
    context->SetDefaultYCoordinate(zero);
    context->SetDefaultSystemInput(il2cpp::NewString(""));
    Hub::GotoSection(SectionID::Bookmarks_Search_Coordinates, context);
  }
};

struct ResourcesUtilities {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "", "ResourcesUtilities">;
  // Pass the native cost list to the one-argument overload.
  static bool CanAfford(ServerManagedReference* costs)
  {
    static const auto* method =
        il2cpp::detail::MethodCall<bool(ServerManagedReference*)>::Resolve(Class::Raw(), "CanAfford", true);
    if (!costs || !method || !il2cpp::detail::ExactScalarMatches(method->return_type, IL2CPP_TYPE_BOOLEAN))
      return false;
    auto* expected = il2cpp_class_from_type(method->parameters[0]);
    if (!expected || !il2cpp_class_is_assignable_from(expected, costs->klass))
      return false;
    const auto result = il2cpp::detail::TryInvoke<bool>(method, nullptr, costs);
    return result && result.value;
  }
};

struct CoursePromptPopupDataContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "CoursePromptPopupDataContext">;

  bool InWarpRange()
  {
    static const bool available = Class::HasField<"IsOutOfWarpRange", bool>();
    return available && !Field<"IsOutOfWarpRange", bool>();
  }
  ServerManagedReference* InstantWarpCost()
  { return Field<"InstantWarpCost", ServerManagedReference*>(); }

  bool HasInstantWarp()
  { return Field<"HasInstantWarp", bool>(); }
  il2cpp::CallResult<bool> TryHasInstantWarp()
  {
    static const bool available = Class::HasField<"HasInstantWarp", bool>();
    return available ? il2cpp::CallResult<bool>{true, HasInstantWarp()} : il2cpp::CallResult<bool>{};
  }
  // A public field, named after it, so the type needs `::` here.
  ::CourseData* CourseData()
  { return Field<"CourseData", ::CourseData*>(); }
  il2cpp::CallResult<::CourseData*> TryCourseData()
  {
    static const bool available = Class::HasField<"CourseData", ::CourseData*>();
    return available ? il2cpp::CallResult<::CourseData*>{true, CourseData()} : il2cpp::CallResult<::CourseData*>{};
  }
};

struct CoursePromptPopupWidget : Widget<CoursePromptPopupDataContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Navigation", "CoursePromptPopupWidget">;

  GenericButtonContext* instantWarpButtonContext()
  { return Field<"_instantWarpButtonContext", GenericButtonContext*>(); }

  void InitiateRegularWarp()
  { Call<"InitiateRegularWarp">(); }
  void OnInstantWarpButtonClick()
  { Call<"OnInstantWarpButtonClick">(); }
};

struct CoursePromptPopupViewController : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ObjectViewer", "CoursePromptPopupViewController">;

  CoursePromptPopupWidget* coursePromptPopupWidget()
  { return Field<"_coursePromptPopupWidget", CoursePromptPopupWidget*>(); }
  il2cpp::CallResult<CoursePromptPopupWidget*> TryPopupWidget()
  {
    static const bool available = Class::HasField<"_coursePromptPopupWidget", CoursePromptPopupWidget*>();
    return available ? il2cpp::CallResult<CoursePromptPopupWidget*>{true, coursePromptPopupWidget()}
                     : il2cpp::CallResult<CoursePromptPopupWidget*>{};
  }
};

// TouchKit's touch; a held touch reports Stationary, which the pan ignores.
struct TKTouch : il2cpp::Object {
  using Class = il2cpp::Class<"TouchKit", "", "TKTouch">;

  unity::TouchPhase phase()
  { return Field<"phase", unity::TouchPhase>(); }
  void SetPhase(unity::TouchPhase phase)
  { SetField<"phase">(phase); }
};

// A bookmark shared in chat. Its text is the markup the game builds from the shared location, with the location's name.
struct BookmarkMessage : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Bookmarks", "BookmarkMessage">;

  il2cpp::CallResult<Il2CppObject*> TryLocation()
  { return TryCall<"get_Location", Il2CppObject*>(); }

  il2cpp::CallResult<Il2CppString*> TryName()
  { return TryCall<"get_Name", Il2CppString*>(); }
  Il2CppString* BeautifiedText()
  { return Get<"BeautifiedText", Il2CppString*>(); }
  bool TrySetBeautifiedText(Il2CppString* value)
  { return value && TryCall<"set_BeautifiedText", void(Il2CppString*)>(value) && BeautifiedText() == value; }
};

// BeautifyBookmarkMessage(message, raw text) builds a chat bookmark's text.
struct BookmarkUtils {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Bookmarks", "BookmarkUtils">;
};
