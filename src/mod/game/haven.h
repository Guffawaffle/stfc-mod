#pragma once

// Haven (the planetary base): help history and exact camera-field observations.
// The generic typed library permits related reference declarations and same-size
// value layouts. Haven's measured camera geometry requires the frozen declared
// classes too; a widened Object field or foreign vector is not that contract.

#include "camera.h"
#include "ui.h"
#include <il2cpp/il2cpp.h>

namespace haven_binding
{
template <class T> bool DeclaredType(const Il2CppType* type)
{
  if constexpr (std::is_pointer_v<T>) {
    using Value = std::remove_cv_t<std::remove_pointer_t<T>>;
    static_assert(il2cpp::detail::Bound<Value>, "Haven reference fields need a named managed class");
    auto* expected = Value::Class::Raw();
    return type && !type->byref && expected && il2cpp_class_from_type(type) == expected;
  } else if constexpr (std::is_same_v<T, unity::Vector3>) {
    return il2cpp::detail::ValueClassMatches(type, unity::Vector3Class(), sizeof(T));
  } else if constexpr (std::is_same_v<T, unity::Quaternion>) {
    using Rotation = il2cpp::Class<"UnityEngine.CoreModule", "UnityEngine", "Quaternion">;
    return il2cpp::detail::ValueClassMatches(type, Rotation::Raw(), sizeof(T));
  } else {
    // ResolveField already establishes the exact Boolean/Single scalar kind.
    static_assert(std::is_same_v<T, bool> || std::is_same_v<T, float>);
    return true;
  }
}

template <il2cpp::Name N, class T, class B> il2cpp::CallResult<T> Field(B* object)
{
  static auto* field = [] {
    auto* found = il2cpp::detail::ResolveField(B::Class::Raw(), N.View(), il2cpp::detail::SlotOf<T>(), false);
    if (found && !DeclaredType<T>(found->type)) {
      il2cpp::Report("[IL2CPP] Haven field " + std::string(N.View()) + " has an incompatible declared type");
      return static_cast<FieldInfo*>(nullptr);
    }
    return found;
  }();
  return object && field ? il2cpp::CallResult<T>{true, il2cpp::detail::ReadField<T>(field, object)}
                         : il2cpp::CallResult<T>{};
}

struct StarbaseManager : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Starbase", "StarbaseManager">;
};
struct StarbaseSectionChanger : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Starbase", "StarbaseSectionChanger">;
};

// A missing binding permits the legacy path lookup. A known but unavailable owner during
// streaming must wait for the next refresh, even if the old scene is still active.
inline il2cpp::CallResult<unity::GameObject*> PlanetaryVisualsHolder()
{
  using Getter              = il2cpp::detail::MethodCall<StarbaseManager*()>;
  static const auto* getter = Getter::Resolve(StarbaseManager::Class::Raw(), "get_Instance", true);
  if (!getter)
    return {};
  const auto instance = Getter::TryRun(getter, nullptr);
  auto       manager  = il2cpp::GcHandle::Strong(instance ? instance.value : nullptr);
  auto*      base     = manager.Get<StarbaseManager>();
  if (!base || !base->Is<StarbaseManager>() || !unity::Alive(base))
    return {true, nullptr};
  const auto section = Field<"_starbaseSectionChanger", StarbaseSectionChanger*>(base);
  if (!section)
    return {};
  auto  root    = il2cpp::GcHandle::Strong(section.value);
  auto* changer = root.Get<StarbaseSectionChanger>();
  if (!changer || !changer->Is<StarbaseSectionChanger>() || !unity::Alive(changer))
    return {true, nullptr};
  return Field<"_planetaryVisualsHolder", unity::GameObject*>(changer);
}
} // namespace haven_binding

struct PlanetaryHelpHistoryContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryHelpHistoryContext">;
};

// The substantive post-refresh endpoint is shared by native mesh arrival and
// material-load completion. Its receiver is used only by the installed detour.
using HavenAssetLodStreaming = il2cpp::Class<"Assembly-CSharp", "", "AssetLODStreaming">;

// A Haven building's static definition.
struct PlanetaryBaseSpec : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "PlanetaryBaseSpec">;

  // The building's internal name, in English.
  std::string BuildingName()
  { return il2cpp::ToUtf8(Get<"BuildingName", Il2CppString*>()); }
};

// One Haven building, placed or in the inventory.
struct PlanetaryBaseBuildingData : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryBaseBuildingData">;

  int64_t BuildingId()
  { return Get<"BuildingId", int64_t>(); }
  int64_t SpecId()
  { return Get<"SpecId", int64_t>(); }
  PlanetaryBaseSpec* Spec()
  { return Get<"Spec", PlanetaryBaseSpec*>(); }
};

// The texts Haven's screens share, such as the template of a building's name.
struct PlanetaryBaseLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryBaseLocaleSettings">;

  LocaleTextContext* PlanetaryBaseModuleNameContext()
  { return Get<"PlanetaryBaseModuleNameContext", LocaleTextContext*>(); }
};

// What a Haven building's level badge (a StationFloatyDetailsWidget, in starbase.h) is bound to.
struct PlanetaryFloatyDetailsContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Prime.Starbase.Scripts.UI", "PlanetaryFloatyDetailsContext">;

  int64_t BuildingId()
  { return Get<"BuildingId", int64_t>(); }
};

// What the action arc offers: a selected building's actions, or Confirm and Cancel while one is being placed.
enum class PlanetaryActionMenuMode : int32_t {
  Selection             = 0,
  PlacementConfirmation = 1,
};

// The arc of buttons (Upgrade, Retrieve, Dismantle, Details) round a selected Haven building, or Confirm and Cancel
// while one is being placed. One instance, opened by ShowActionMenu and closed by HideActionMenu.
struct PlanetaryActionsWidget : Widget<PlanetaryBaseBuildingData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Starbase", "PlanetaryActionsWidget">;

  unity::RectTransform* transformActionMenu()
  { return Field<"_transformActionMenu", unity::RectTransform*>(); }
  GenericButtonWidget* buttonDetail()
  { return Field<"_buttonDetail", GenericButtonWidget*>(); }
  GenericButtonWidget* buttonUpgrade()
  { return Field<"_buttonUpgrade", GenericButtonWidget*>(); }
  GenericButtonWidget* buttonRetrieve()
  { return Field<"_buttonRetrieve", GenericButtonWidget*>(); }
  GenericButtonWidget* buttonDismantle()
  { return Field<"_buttonDismantle", GenericButtonWidget*>(); }
  GenericButtonWidget* buttonHelpHistory()
  { return Field<"_buttonHelpHistory", GenericButtonWidget*>(); }
  bool isShowing()
  { return Field<"_isShowing", bool>(); }
  PlanetaryBaseBuildingData* cachedBuildingData()
  { return Field<"_cachedBuildingData", PlanetaryBaseBuildingData*>(); }
};
