#pragma once

// The showcase's spawned officer and the exact active native orbit provider.
#include "app.h"
#include "camera.h"
#include "inventory.h"
#include "ui.h"
#include <cstdint>
#include <il2cpp/il2cpp.h>
#include <unity/core.h>
#include <unity/ui.h>

struct OfficerShowcaseActor : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerShowcaseActor">;
};
struct OfficerCinematicActorInstance : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Cinematic", "CinematicDirector/ActorInstance">;
};
struct OfficerCinematicDirector : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.Cinematic", "CinematicDirector">;
};
struct OfficerShowcaseStoryboard : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerShowcaseStoryboard">;
  InventorySectionContext* inventorySectionContext()
  { return Field<"_inventorySectionContext", InventorySectionContext*>(); }
  il2cpp::CallResult<unity::GameObject*> TryOfficer()
  {
    static auto* instance_field = il2cpp::detail::ResolveField(OfficerCinematicActorInstance::Class::Raw(), "Instance",
                                                               il2cpp::detail::SlotOf<unity::GameObject*>(), false);
    auto         director       = il2cpp::GcHandle::Strong(Field<"_director", OfficerCinematicDirector*>());
    if (!director || !instance_field)
      return {};
    OfficerCinematicActorInstance* actor = nullptr;
    const auto observed = director.Get<OfficerCinematicDirector>()
                              ->TryCall<"TryGetActor", bool(int32_t, OfficerCinematicActorInstance*&)>(1, actor);
    if (!observed)
      return {};
    if (!observed.value)
      return {true, nullptr};
    auto owner = il2cpp::GcHandle::Strong(actor);
    return owner ? il2cpp::CallResult<unity::GameObject*>{true, il2cpp::detail::ReadField<unity::GameObject*>(
                                                                    instance_field, owner.Get())}
                 : il2cpp::CallResult<unity::GameObject*>{};
  }
  il2cpp::CallResult<bool> TryDirectorOwnsStoryboard()
  {
    auto       director = il2cpp::GcHandle::Strong(Field<"_director", OfficerCinematicDirector*>());
    const auto active =
        director ? director.Get<OfficerCinematicDirector>()->TryCall<"get_ActiveStoryboard", il2cpp::Object*()>()
                 : il2cpp::CallResult<il2cpp::Object*>{};
    return active ? il2cpp::CallResult<bool>{true, active.value == this} : il2cpp::CallResult<bool>{};
  }
  il2cpp::CallResult<bool> TryIs2D()
  {
    static const bool available = Class::HasField<"_activeOfficerIs2D", bool>();
    return available ? il2cpp::CallResult<bool>{true, Field<"_activeOfficerIs2D", bool>()} : il2cpp::CallResult<bool>{};
  }
  il2cpp::CallResult<bool> TryOwnsTransform(unity::Transform* target)
  {
    auto root = il2cpp::GcHandle::Strong(transform());
    if (!unity::Alive(target) || !unity::Alive(root.Get()))
      return {};
    const auto direct = target->TryCall<"IsChildOf", bool(unity::Transform*)>(root.Get<unity::Transform>());
    if (!direct || direct.value)
      return direct;
    auto director = il2cpp::GcHandle::Strong(Field<"_director", OfficerCinematicDirector*>());
    auto parent   = il2cpp::GcHandle::Strong(
        unity::Alive(director.Get()) ? director.Get<OfficerCinematicDirector>()->transform() : nullptr);
    return unity::Alive(parent.Get())
               ? target->TryCall<"IsChildOf", bool(unity::Transform*)>(parent.Get<unity::Transform>())
               : il2cpp::CallResult<bool>{};
  }
};
struct OfficerInventorySectionContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerInventorySectionContext">;
};
struct OfficerShowcaseViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerShowcaseViewController">;
  unity::TMP_Text* FontDonor()
  {
    auto label  = il2cpp::GcHandle::Strong(Field<"_tabName", TextLocalizer*>());
    auto target = il2cpp::GcHandle::Strong(label ? label.Get<TextLocalizer>()->Target() : nullptr);
    return target ? target.Get<il2cpp::Object>()->As<unity::TMP_Text>() : nullptr;
  }
};
namespace officer_showcase_binding
{
enum class NativeOrbitState { kUnavailable, kTransition, kOtherProvider, kOutsideStage, kReady };
struct NativeOrbitObservation {
  NativeOrbitState    state          = NativeOrbitState::kUnavailable;
  OrbitFrameProvider* provider       = nullptr;
  bool                provider_owned = false, pivot_owned = false, target_owned = false;
};
inline NativeOrbitObservation NativeOrbit(OfficerShowcaseStoryboard* board)
{
  auto controller = il2cpp::GcHandle::Strong(MonoSingleton<CameraController>::Existing());
  if (!controller)
    return {};
  const auto active     = controller.Get<CameraController>()->TryCall<"get_CurrentProvider", FrameProvider*()>();
  const auto transition = controller.Get<CameraController>()->TryCall<"get_IsTransitioning", bool()>();
  if (!active || !transition)
    return {};
  if (transition.value)
    return {NativeOrbitState::kTransition};
  auto  provider = il2cpp::GcHandle::Strong(active.value);
  auto* orbit    = unity::Alive(provider.Get()) ? provider.Get<il2cpp::Object>()->As<OrbitFrameProvider>() : nullptr;
  if (!orbit)
    return {NativeOrbitState::kOtherProvider};
  auto       transform = il2cpp::GcHandle::Strong(orbit->transform());
  const auto owns      = board->TryOwnsTransform(transform.Get<unity::Transform>());
  auto       pivot     = il2cpp::GcHandle::Strong(orbit->orbitPivot());
  auto       target    = il2cpp::GcHandle::Strong(orbit->lookTarget());
  auto       pivot_transform =
      il2cpp::GcHandle::Strong(unity::Alive(pivot.Get()) ? pivot.Get<TargetController>()->transform() : nullptr);
  auto target_transform =
      il2cpp::GcHandle::Strong(unity::Alive(target.Get()) ? target.Get<TargetController>()->transform() : nullptr);
  const auto owns_pivot  = board->TryOwnsTransform(pivot_transform.Get<unity::Transform>());
  const auto owns_target = board->TryOwnsTransform(target_transform.Get<unity::Transform>());
  const bool a = owns && owns.value, b = owns_pivot && owns_pivot.value, c = owns_target && owns_target.value;
  return {a || b || c ? NativeOrbitState::kReady : NativeOrbitState::kOutsideStage, orbit, a, b, c};
}
inline il2cpp::CallResult<unity::Camera*> PrimaryCamera()
{
  auto controller = il2cpp::GcHandle::Strong(MonoSingleton<CameraController>::Existing());
  return controller ? controller.Get<CameraController>()->TryCall<"get_PrimaryCamera", unity::Camera*()>()
                    : il2cpp::CallResult<unity::Camera*>{};
}
} // namespace officer_showcase_binding
