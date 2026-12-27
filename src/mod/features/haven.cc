// Station cameras: interior_zoom_scale preserves the native close view while extending the blended output.
// Haven, the planetary base: [graphics] haven_zoom extends camera zoom-out with reversible road depth bias;
// hide_haven_water controls water independently. [ui] reverse_haven_history lists help history newest first.

#include "config.h"
#include "features/features.h"
#include "features/station_camera.h"
#include "features/store_input.h"
#include "haven_visuals_policy.h"
#include "shortcuts.h"

#include "game/camera.h"
#include "game/haven.h"
#include "game/haven_orbit.h"
#include "game/starbase.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <concepts>
#include <functional>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{
// --- Shared station blend zoom ---
bool haven_zoom_installed = false;

// Discovery is shared by road bias and water. Persistent records hold weak references; every native operation
// reacquires local strong custody and a checked identity. Unavailable observations never become false or zero.
class HavenVisualBackend;
class HavenVisualAccess
{
public:
  HavenVisualAccess(const il2cpp::GcHandle& weak, const HavenVisualBackend& backend);
  haven_visuals::AccessState State() const
  { return state_; }
  const void* Token() const
  { return root_.Get(); }
  std::optional<int32_t> Id();
  std::optional<bool>    ReadEnabled();
  bool                   WriteEnabled(bool value);
  std::optional<float>   ReadDepth(size_t property);
  bool                   WriteDepth(size_t property, float value);

private:
  il2cpp::Object*            Live() const;
  il2cpp::GcHandle           root_;
  const HavenVisualBackend&  backend_;
  haven_visuals::AccessState state_ = haven_visuals::AccessState::Unavailable;
};

class HavenVisualBackend
{
public:
  using Weak   = il2cpp::GcHandle;
  using Object = unity::GameObject*;

  explicit HavenVisualBackend(std::function<bool()> current = {})
      : current_(std::move(current))
  {
  }
  bool Current() const
  { return !current_ || current_(); }
  HavenVisualAccess Acquire(const Weak& weak)
  { return {weak, *this}; }
  Weak Retain(const HavenVisualAccess& access)
  { return Weak::Weak(reinterpret_cast<Il2CppObject*>(const_cast<void*>(access.Token()))); }
  Weak Retain(Object object)
  { return Weak::Weak(object); }

  Object GetOwner(const Weak& weak)
  {
    // Keep both the previous and newly found owners rooted through the complete cache refresh.
    current_owner_ = Weak::Strong(weak.Get());
    auto* object   = current_owner_.Get<unity::GameObject>();
    return IsActiveOwner(object) ? object : nullptr;
  }
  Object FindOwner()
  {
    auto found = haven_binding::PlanetaryVisualsHolder();
    if (!found) {
      auto path = HoldString(il2cpp::NewString("StarbaseRoot/StarbaseManager/StarbasePlanetaryVisualsHolder"));
      if (!path)
        return nullptr;
      found = unity::GameObject::TryFind(reinterpret_cast<Il2CppString*>(path.Get()));
    }
    if (!found || !found.value)
      return nullptr;
    found_owner_ = Weak::Strong(found.value);
    auto* object = found_owner_.Get<unity::GameObject>();
    return IsActiveOwner(object) ? object : nullptr;
  }

  bool ScanOwner(Object object, std::vector<Weak>& roads, std::vector<Weak>& water)
  {
    auto owner = Weak::Strong(object);
    if (!owner || !IsActiveOwner(owner.Get<unity::GameObject>()))
      return false;
    auto* type      = unity::Renderer::Class::TypeObject();
    auto  type_root = Weak::Strong(type ? &type->object : nullptr);
    if (!type_root)
      return false;
    const auto observed = owner.Get<unity::GameObject>()->TryComponentsInChildren(
        reinterpret_cast<Il2CppReflectionType*>(type_root.Get()), true);
    if (!observed || !observed.value)
      return false;
    auto components = Weak::Strong(observed.value);
    if (!components)
      return false;
    auto checked = il2cpp::TryReferenceArray<unity::Component*>(components.Get());
    if (!checked || !checked.value || checked.value->size() > 4096)
      return false; // Admission failure, never a silently truncated scene snapshot.
    const auto                      count = checked.value->size();
    std::unordered_set<const void*> road_seen, water_seen;
    for (size_t i = 0; i < count; ++i) {
      auto* candidate = (*reinterpret_cast<il2cpp::Array<unity::Component*>*>(components.Get()))[i];
      if (!candidate)
        continue;
      auto component = Weak::Strong(candidate);
      if (!component)
        return false;
      auto* renderer = component.Get<il2cpp::Object>()->As<unity::Renderer>();
      if (!renderer)
        continue; // The actual non-generic result is Component[], not Renderer[].
      const auto materials_observed = renderer->TrySharedMaterials();
      if (!materials_observed || !materials_observed.value)
        return false;
      auto materials = Weak::Strong(materials_observed.value);
      if (!materials)
        return false;
      const auto material_array = il2cpp::TryReferenceArray<unity::Material*>(materials.Get());
      if (!material_array || !material_array.value || material_array.value->size() > 16)
        return false;
      bool       has_water      = false;
      const auto material_count = material_array.value->size();
      for (size_t j = 0; j < material_count; ++j) {
        auto* item = (*reinterpret_cast<il2cpp::Array<unity::Material*>*>(materials.Get()))[j];
        if (!item)
          continue;
        auto material = Weak::Strong(item);
        if (!material)
          return false;
        const auto name = Name(material.Get<il2cpp::Object>());
        if (!name)
          return false;
        const bool road_candidate = IsRoadName(*name), water_candidate = *name == "mat_PB_water";
        if (!road_candidate && !water_candidate)
          continue;
        const auto shader_observed = material.Get<unity::Material>()->TryShader();
        if (!shader_observed || !shader_observed.value)
          return false;
        auto shader = Weak::Strong(shader_observed.value);
        if (!shader || !shader.Get<il2cpp::Object>()->Is<unity::Shader>())
          return false;
        const auto shader_name = Name(shader.Get<il2cpp::Object>());
        if (!shader_name)
          return false;
        if (road_candidate && *shader_name == "Custom/LitMSAE" && road_seen.insert(material.Get()).second) {
          if (roads.size() == haven_visuals::kRoadLimit)
            return false;
          auto weak = Weak::Weak(material.Get());
          if (!weak)
            return false;
          roads.push_back(std::move(weak));
        }
        has_water |= water_candidate && *shader_name == "Custom/WaterLite";
      }
      if (has_water && water_seen.insert(component.Get()).second) {
        if (water.size() == haven_visuals::kWaterLimit)
          return false;
        auto weak = Weak::Weak(component.Get());
        if (!weak)
          return false;
        water.push_back(std::move(weak));
      }
    }
    return IsActiveOwner(owner.Get<unity::GameObject>());
  }
  Il2CppString* Property(size_t index) const
  {
    if (index >= properties_.size())
      return nullptr;
    if (!properties_[index])
      properties_[index] = HoldString(il2cpp::NewString(index == 0 ? "_OffsetFactor" : "_OffsetUnits"));
    return reinterpret_cast<Il2CppString*>(properties_[index].Get());
  }

private:
  static Weak HoldString(Il2CppString* value)
  { return Weak::Strong(value ? &value->object : nullptr); }
  static bool IsActiveOwner(Object object)
  {
    if (!object || !object->Is<unity::GameObject>())
      return false;
    const auto alive  = unity::TryAlive(object);
    const auto active = alive && alive.value ? object->TryActiveInHierarchy() : il2cpp::CallResult<bool>{};
    return active && active.value;
  }
  static std::optional<std::string> Name(il2cpp::Object* object)
  {
    const auto observed = unity::TryName(object);
    if (!observed || !observed.value)
      return std::nullopt;
    auto text = HoldString(observed.value);
    return text && text.Get<il2cpp::Object>()->Is<Il2CppString>()
               ? std::optional{il2cpp::ToUtf8(reinterpret_cast<Il2CppString*>(text.Get()))}
               : std::nullopt;
  }
  static bool IsRoadName(std::string_view name)
  {
    static constexpr std::string_view prefixes[] = {
        "mat_PB_3101101_asphalt_", "mat_PB_3101201_asphalt_", "mat_PB_3101301_asphalt_", "mat_PB_3101401_asphalt_",
        "mat_PB_3101501_asphalt_", "mat_PB_3101601_asphalt_", "mat_PB_3101701_asphalt_"};
    return std::ranges::any_of(prefixes, [&](auto prefix) { return name.starts_with(prefix); });
  }
  mutable std::array<Weak, 2> properties_;
  Weak                        current_owner_, found_owner_;
  std::function<bool()>       current_;
};

HavenVisualAccess::HavenVisualAccess(const il2cpp::GcHandle& weak, const HavenVisualBackend& backend)
    : backend_(backend)
{
  if (!weak.Get()) {
    state_ = haven_visuals::AccessState::Gone;
    return;
  }
  root_ = il2cpp::GcHandle::Strong(weak.Get());
  if (!root_)
    return;
  auto* object = root_.Get<il2cpp::Object>();
  if (!object || !object->Is<unity::UnityObject>())
    return;
  const auto alive = unity::TryAlive(object);
  if (alive)
    state_ = alive.value ? haven_visuals::AccessState::Ready : haven_visuals::AccessState::Gone;
}
il2cpp::Object* HavenVisualAccess::Live() const
{
  if (!backend_.Current())
    return nullptr;
  auto*      object = root_.Get<il2cpp::Object>();
  const auto alive  = object ? unity::TryAlive(object) : il2cpp::CallResult<bool>{};
  return alive && alive.value ? object : nullptr;
}
std::optional<int32_t> HavenVisualAccess::Id()
{
  const auto observed = unity::TryInstanceId(Live());
  return observed ? std::optional{observed.value} : std::nullopt;
}
std::optional<bool> HavenVisualAccess::ReadEnabled()
{
  auto*      object   = Live();
  auto*      renderer = object ? object->As<unity::Renderer>() : nullptr;
  const auto observed = renderer ? renderer->TryEnabled() : il2cpp::CallResult<bool>{};
  return observed ? std::optional{observed.value} : std::nullopt;
}
bool HavenVisualAccess::WriteEnabled(bool value)
{
  auto* object   = Live();
  auto* renderer = object ? object->As<unity::Renderer>() : nullptr;
  return renderer && backend_.Current() && renderer->TrySetEnabled(value).succeeded;
}
std::optional<float> HavenVisualAccess::ReadDepth(size_t property)
{
  auto*      object   = Live();
  auto*      material = object ? object->As<unity::Material>() : nullptr;
  auto*      name     = backend_.Property(property);
  const auto has      = material && name ? material->TryHasProperty(name) : il2cpp::CallResult<bool>{};
  const auto observed = has && has.value ? material->TryGetFloat(name) : il2cpp::CallResult<float>{};
  return observed ? std::optional{observed.value} : std::nullopt;
}
bool HavenVisualAccess::WriteDepth(size_t property, float value)
{
  auto*      object   = Live();
  auto*      material = object ? object->As<unity::Material>() : nullptr;
  auto*      name     = backend_.Property(property);
  const auto has      = material && name ? material->TryHasProperty(name) : il2cpp::CallResult<bool>{};
  return has && has.value && backend_.Current() && material->TrySetFloat(name, value).succeeded;
}

class HavenVisualOwner
{
public:
  void SceneChanging(bool ready = false, const char* reason = "native reset")
  {
    // Native callbacks can reenter an application. Only invalidate authority
    // here: the current episode may still hold spans into the cached vectors.
    // Coalesce streaming bursts without starvation; reentry must defer work.
    const bool already_pending_ready = ready && cache_.IsReady() && !cache_.IsPublished() && !busy_;
    cache_.Invalidate(ready);
    if (!already_pending_ready)
      changed_frame_ = unity::Time::frameCount();
    applied_epoch_ = 0;
    retry_         = {};
    dirty_reason_  = reason;
  }
  bool MaterialEventsRelevant() const
  { return cache_.IsReady() && bool(cache_.Owner()) && (desired_expanded_ || desired_hidden_); }
  uint64_t Generation() const
  { return cache_.Epoch(); }
  void StreamPayloadUnavailable(uint64_t epoch)
  {
    if (cache_.Epoch() == epoch && MaterialEventsRelevant())
      SceneChanging(true, "unavailable streamed payload custody");
  }
  void MaterialsChanged(unity::GameObject* object)
  {
    if (!object || !MaterialEventsRelevant())
      return;
    const auto epoch            = cache_.Epoch();
    auto       owner            = il2cpp::GcHandle::Strong(cache_.Owner().Get());
    auto       candidate        = il2cpp::GcHandle::Strong(object);
    const auto retry_membership = [&] {
      if (cache_.Epoch() == epoch)
        SceneChanging(true, "unavailable streamed-object ownership");
    };
    if (!owner || !candidate) {
      retry_membership();
      return;
    }
    if (!candidate.Get<il2cpp::Object>()->Is<unity::GameObject>())
      return;
    const auto owner_alive     = unity::TryAlive(owner.Get<unity::GameObject>());
    const auto candidate_alive = unity::TryAlive(candidate.Get<unity::GameObject>());
    if (!owner_alive || !owner_alive.value || !candidate_alive) {
      retry_membership();
      return;
    }
    if (!candidate_alive.value)
      return;
    const auto root_transform = owner.Get<unity::GameObject>()->TryCall<"get_transform", unity::Transform*>();
    auto       root           = il2cpp::GcHandle::Strong(root_transform ? root_transform.value : nullptr);
    const auto own_transform  = candidate.Get<unity::GameObject>()->TryCall<"get_transform", unity::Transform*>();
    auto       node           = il2cpp::GcHandle::Strong(own_transform ? own_transform.value : nullptr);
    if (!root || !node) {
      retry_membership();
      return;
    }
    std::unordered_set<const void*> visited;
    while (root && node && visited.insert(node.Get()).second) {
      if (node.Get() == root.Get()) {
        if (cache_.Epoch() == epoch)
          SceneChanging(true, "native mesh/material refresh");
        return;
      }
      const auto parent = node.Get<unity::Transform>()->TryCall<"get_parent", unity::Transform*>();
      if (!parent) {
        retry_membership();
        return;
      }
      node = il2cpp::GcHandle::Strong(parent ? parent.value : nullptr);
      if (parent.value && !node) {
        retry_membership();
        return;
      }
    }
    if (node)
      retry_membership();
  }
  void Apply(bool expanded, bool hidden)
  {
    qualified_since_frame_ = true;
    Attempt([&] {
      const auto now         = std::chrono::steady_clock::now();
      const bool was_enabled = desired_expanded_ || desired_hidden_;
      if (desired_expanded_ != expanded || desired_hidden_ != hidden)
        retry_ = {};
      desired_expanded_ = expanded;
      desired_hidden_   = hidden;
      if (!was_enabled && (expanded || hidden))
        cache_.Invalidate(false);
      if (!expanded && !hidden && !owned_.Pending())
        return;
      const auto         epoch = cache_.Epoch();
      HavenVisualBackend backend([this, epoch] { return cache_.Epoch() == epoch; });
      if (!expanded && !hidden) {
        Restore(backend, now, epoch);
        return;
      }
      if (!cache_.IsReady()) {
        const auto observed =
            haven_orbit_binding::Starbase::Class::TryCall<"get_Instance", haven_orbit_binding::Starbase*>();
        auto       manager = il2cpp::GcHandle::Strong(observed ? observed.value : nullptr);
        const auto ready =
            manager && unity::Alive(manager.Get<haven_orbit_binding::Starbase>())
                ? manager.Get<haven_orbit_binding::Starbase>()->TryCall<"get_AreInitialVisualsReady", bool>()
                : il2cpp::CallResult<bool>{};
        if (!ready || !ready.value) {
          Restore(backend, now, epoch);
          return; // Cheap native readiness only while a generation is pending.
        }
        cache_.SetReady(epoch, true);
      }
      if (cache_.IsPublished() && applied_epoch_ == epoch && applied_expanded_ == expanded && applied_hidden_ == hidden)
        return;
      if (cache_.Epoch() != epoch || unity::Time::frameCount() == changed_frame_)
        return; // Let native streaming/lighting callers finish their frame.
      const bool was_published = cache_.IsPublished();
      const auto start         = Clock::now();
      if (!cache_.Refresh(backend, now)) {
        Restore(backend, now, epoch);
        return; // Failed-only cache recovery; never a periodic successful scan.
      }
      if (!was_published)
        spdlog::debug("[HavenZoom] visual generation={} published roads={} water={} reason={} scan_us={}", epoch,
                      cache_.Roads().size(), cache_.Water().size(), dirty_reason_,
                      std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - start).count());
      if (now < retry_)
        return;
      const bool verified = owned_.Apply(backend, cache_.Roads(), cache_.Water(), expanded, hidden);
      if (cache_.Epoch() != epoch || !cache_.IsPublished())
        return; // A callback during a setter must not acknowledge a stale cohort.
      applied_epoch_    = verified ? epoch : 0;
      applied_expanded_ = expanded;
      applied_hidden_   = hidden;
      retry_            = verified ? Clock::time_point{} : now + std::chrono::seconds(1);
    });
  }
  void Frame()
  {
    Attempt([&] {
      const bool qualified = std::exchange(qualified_since_frame_, false);
      if (!qualified && was_qualified_)
        SceneChanging(false, "left qualified Haven camera");
      was_qualified_ = qualified;
      if (qualified || !owned_.Pending())
        return;
      const auto now = Clock::now();
      if (now < retry_)
        return;
      const auto         epoch = cache_.Epoch();
      HavenVisualBackend backend([this, epoch] { return cache_.Epoch() == epoch; });
      Restore(backend, now, epoch);
      if (cache_.Epoch() != epoch)
        return;
      desired_expanded_ = desired_hidden_ = false;
    }); // No scene discovery outside a qualified Haven camera callback.
  }

private:
  void Restore(HavenVisualBackend& backend, std::chrono::steady_clock::time_point now, uint64_t epoch)
  {
    if (now < retry_ || !owned_.Pending())
      return;
    const bool restored = owned_.Apply(backend, {}, {}, false, false);
    if (cache_.Epoch() != epoch)
      return;
    applied_epoch_ = 0;
    retry_         = restored ? Clock::time_point{} : now + std::chrono::seconds(1);
  }
  template <class F> void Attempt(F&& action)
  {
    try {
      (void)haven_visuals::RunExclusive(busy_, std::forward<F>(action));
    } catch (...) {
      if (!std::exchange(reported_, true)) {
        try {
          spdlog::warn("[HavenZoom] Visual observations unavailable; retained changes await checked restoration");
        } catch (...) {
        }
      }
    }
  }
  using Clock = std::chrono::steady_clock;
  haven_visuals::SnapshotCache<HavenVisualBackend> cache_;
  haven_visuals::OwnedVisuals<HavenVisualBackend>  owned_;
  Clock::time_point                                retry_{};
  uint64_t                                         applied_epoch_ = 0;
  int32_t                                          changed_frame_ = -1;
  const char*                                      dirty_reason_  = "initial qualified scene";
  bool desired_expanded_ = false, desired_hidden_ = false, applied_expanded_ = false, applied_hidden_ = false;
  bool qualified_since_frame_ = false, was_qualified_ = false, reported_ = false, busy_ = false;
};
HavenVisualOwner* HavenVisuals()
{
  // Runtime-owned weak handles must not be destroyed after Unity shuts down.
  static auto* visuals = new (std::nothrow) HavenVisualOwner;
  return visuals;
}
void HavenVisualsFrame()
{
  if (auto* visuals = HavenVisuals())
    visuals->Frame();
}

void PlanetaryStarbaseManager_ResetInitialVisualLoadState_Hook(auto original, haven_orbit_binding::Starbase* _this)
{
  if (auto* visuals = HavenVisuals())
    visuals->SceneChanging(false, "initial visual reset");
  original(_this);
}
void PlanetaryStarbaseManager_ClearMapModuleVisualState_Hook(auto original, haven_orbit_binding::Starbase* _this)
{
  if (auto* visuals = HavenVisuals())
    visuals->SceneChanging(false, "map module reset");
  original(_this);
}
void AssetLODStreaming_RefreshMeshAndMaterial_Hook(auto original, il2cpp::Object* _this, unity::GameObject* object)
{
  auto* visuals = HavenVisuals();
  if (!visuals || !visuals->MaterialEventsRelevant()) {
    original(_this, object);
    return; // No Unity lookups or GC handles for non-Haven streaming.
  }
  const auto epoch = visuals->Generation();
  auto       root  = il2cpp::GcHandle::Strong(object);
  original(_this, object);
  if (root)
    visuals->MaterialsChanged(root.Get<unity::GameObject>());
  else if (object)
    visuals->StreamPayloadUnavailable(epoch);
}

// Haven's zoom blends between two planetary orbits, each pinned to one radius (min == max) and sitting on it. Reads
// that radius, or nothing for any other kind of endpoint.
std::optional<float> HavenOrbitRadius(FrameProvider* provider)
{ return haven_orbit_binding::Radius(provider ? provider->As<AbstractOrbitFrameProvider>() : nullptr); }

// Every value is finite: NaN and infinity both fail.
bool HavenFinite(std::floating_point auto... values)
{ return (std::isfinite(values) && ...); }

// Interior orbit constraints can be disabled or allow a range. The current native radius, rather than its
// limits, identifies the endpoint; no constraint asset is read as a new baseline or changed.
std::optional<float> InteriorOrbitRadius(FrameProvider* provider)
{
  auto* orbit = provider ? provider->As<OrbitFrameProvider>() : nullptr;
  if (!orbit || orbit->Is<PlanetaryOrbitFrameProvider>())
    return std::nullopt;
  const auto radius = haven_binding::Field<"_radius", float>(orbit);
  return radius && std::isfinite(radius.value) && radius.value > 0 ? std::optional{radius.value} : std::nullopt;
}

struct StationCameraState {
  il2cpp::GcHandle    blend;
  station_camera::View view;
  bool                 dragging = false;
  bool                 widget_drag = false;
  unity::Vector2       pointer{};
  int32_t              frame = -1;
};

StationCameraState& StationCamera()
{
  // The weak handle is cleared on exit/reset, while IL2CPP can still be called.
  static auto* state = new StationCameraState;
  return *state;
}

bool InStationInterior()
{
  auto* sections = Hub::Sections();
  return sections && sections->CurrentSection() == SectionID::Starbase_Interior;
}

bool IsCurrentProvider(FrameProvider* provider)
{
  const auto controller = CameraController::Class::TryCall<"get_Instance", CameraController*>();
  const auto current    = controller && controller.value
                              ? controller.value->TryCall<"get_CurrentProvider", FrameProvider*>()
                              : il2cpp::CallResult<FrameProvider*>{};
  return current && current.value == provider;
}

bool StationCameraEnabled()
{
  const auto& config = Config::Get();
  return StationOrbitInputInstalled() && config.graphics.station_camera_orbit && config.patches.interiorzoomhooks
         && config.control.hotkeys_enabled && !config.control.use_scopely_hotkeys;
}

void StationCameraInput(StationCameraState& state, unity::Quaternion native)
{
  unity::Key::Poll();
  const auto focused = unity::Application::Class::TryCall<"get_isFocused", bool>();
  if (!focused || !focused.value || unity::Key::IsInputFocused()) {
    state.dragging = false;
    return;
  }
  namespace input       = haven_orbit_binding;
  const bool reset      = Shortcut::IsDown(Action::kHavenOrbitReset);
  const auto held_key   = state.dragging && state.widget_drag ? input::IsMiddleButton : nullptr;
  const bool held       = !reset && Shortcut::IsPressedWhen(Action::kHavenOrbitDrag, held_key);
  const bool continuing = held && state.dragging;
  state.dragging        = false;
  if (!held && !reset)
    return;
  auto* tutorial = Hub::Tutorial();
  if (!tutorial || !tutorial->IsSceneInputAllowed() || !ShortcutsManager::CanUseShortcuts())
    return;
  if (reset) {
    if (Shortcut::IsDownWhen(Action::kHavenOrbitReset, input::OrbitPressAllowed))
      state.view = {};
    return;
  }
  const auto over = input::PointerOverUi();
  if (!over
      || (!continuing
          && !Shortcut::IsDownWhen(Action::kHavenOrbitDrag, over.value ? input::WidgetOrbitPressAllowed : nullptr)))
    return;
  const auto position = unity::Input::TryMousePosition();
  if (!position || !HavenFinite(position.value.x, position.value.y))
    return;
  const unity::Vector2 delta{position.value.x - state.pointer.x, position.value.y - state.pointer.y};
  state.pointer  = {position.value.x, position.value.y};
  state.dragging = true;
  if (!continuing)
    state.widget_drag = over.value;
  if (continuing && HavenFinite(delta.x, delta.y) && (delta.x != 0 || delta.y != 0))
    state.view.DragOrbit(delta, native);
}

void ApplyStationCamera(BlendFrameProvider* blend, CameraFrame* result, unity::Vector3 eye, unity::Quaternion native,
                        float distance)
{
  const auto frame = unity::Time::frameCount();
  if (frame < 0 || !HavenFinite(distance, eye.x, eye.y, eye.z) || distance <= 0)
    return;
  auto& state = StationCamera();
  if (state.blend.Get() != blend || frame < state.frame || frame - state.frame > 1) {
    state       = {};
    state.blend = il2cpp::GcHandle::Weak(blend);
    if (!state.blend)
      return;
  }
  if (frame != state.frame) {
    state.frame = frame;
    StationCameraInput(state, native);
  }
  if (!state.view.Active())
    return;
  const auto look      = state.view.Rotation(native);
  const auto eye_moved = station_camera::View::Position(eye, native, look, distance);
  if (!HavenFinite(eye_moved.x, eye_moved.y, eye_moved.z, look.x, look.y, look.z, look.w))
    return;
  result->SetPosition(eye_moved);
  result->SetRotation(look);
}

void BlendFrameProvider_UpdateCameraFrame_Hook(auto original, BlendFrameProvider* _this, unity::Camera* camera)
{
  // Native input, constraints and endpoint updates run first. Only this blend's newly generated output is extended;
  // endpoint assets and normalized LOD stay native.
  original(_this, camera);
  const bool interior = InteriorZoomInstalled() && InStationInterior() && IsCurrentProvider(_this);
  if (!interior && !haven_zoom_installed)
    return;
  const bool station_controls = interior && StationCameraEnabled();
  const auto scale            = Config::Get().graphics.interior_zoom_scale;
  if (interior && !station_controls && (!std::isfinite(scale) || scale <= 1.0f))
    return;
  auto       max_zoom = interior ? 0.0f : Config::Get().graphics.haven_zoom;
  const bool hidden   = !interior && Config::Get().graphics.hide_haven_water;
  if (!interior && (!std::isfinite(max_zoom) || max_zoom <= 0.0f) && !hidden)
    return; // Pending interventions still drain through this feature's existing frame callback.

  const auto source_observed = haven_binding::Field<"_sourceFrameProvider", FrameProvider*>(_this);
  const auto target_observed = haven_binding::Field<"_targetFrameProvider", FrameProvider*>(_this);
  auto*      source          = source_observed ? source_observed.value : nullptr;
  auto*      target          = target_observed ? target_observed.value : nullptr;
  const auto source_distance = interior ? InteriorOrbitRadius(source) : HavenOrbitRadius(source);
  const auto target_distance =
      source_distance ? (interior ? InteriorOrbitRadius(target) : HavenOrbitRadius(target)) : std::nullopt;
  if (!target_distance)
    return;
  const float source_radius = *source_distance, target_radius = *target_distance;
  if (source_radius == target_radius)
    return;
  if (interior) {
    max_zoom = std::max(source_radius, target_radius) * scale;
    if (!std::isfinite(max_zoom) && !station_controls)
      return;
  }

  auto*      source_orbit = source->As<AbstractOrbitFrameProvider>();
  auto*      target_orbit = target->As<AbstractOrbitFrameProvider>();
  const auto pivot_a      = haven_binding::Field<"_orbitPivot", TargetController*>(source_orbit);
  const auto pivot_b      = haven_binding::Field<"_orbitPivot", TargetController*>(target_orbit);
  const auto look_a       = haven_binding::Field<"_lookTarget", TargetController*>(source_orbit);
  const auto look_b       = haven_binding::Field<"_lookTarget", TargetController*>(target_orbit);
  // Haven shares one pivot. The station endpoints each look at their own independently panned pivot.
  if (!pivot_a || !pivot_b || !look_a || !look_b || !pivot_a.value || !pivot_b.value || look_a.value != pivot_a.value
      || look_b.value != pivot_b.value || (!interior && pivot_b.value != pivot_a.value))
    return;
  const auto source_frame_observed = haven_binding::Field<"_sourceFrame", CameraFrame*>(_this);
  const auto target_frame_observed = haven_binding::Field<"_targetFrame", CameraFrame*>(_this);
  const auto result_observed       = haven_binding::Field<"_blendedCameraFrame", EditableCameraFrame*>(_this);
  const auto curve_observed        = haven_binding::Field<"_blendCurve", unity::AnimationCurve*>(_this);
  const auto low                   = haven_binding::Field<"_softLimitMin", float>(_this);
  const auto high                  = haven_binding::Field<"_softLimitMax", float>(_this);
  const auto blend_ratio           = haven_binding::Field<"_blendRatio", float>(_this);
  if (!source_frame_observed || !target_frame_observed || !result_observed || !curve_observed || !low || !high
      || !blend_ratio)
    return;
  auto*        source_frame = source_frame_observed.value;
  auto*        target_frame = target_frame_observed.value;
  CameraFrame* result       = result_observed.value;
  auto*        curve        = curve_observed.value;
  const auto   minimum = low.value, maximum = high.value, ratio = blend_ratio.value;
  if (!source_frame || !target_frame || !result || !curve || source_frame == target_frame || result == source_frame
      || result == target_frame || !HavenFinite(minimum, maximum, ratio) || minimum < 0.0f || maximum > 1.0f
      || maximum <= minimum)
    return;

  const auto position_observed   = haven_binding::Field<"_position", unity::Vector3>(result);
  const auto rotation_a          = haven_binding::Field<"_rotation", unity::Quaternion>(source_frame);
  const auto rotation_b          = haven_binding::Field<"_rotation", unity::Quaternion>(target_frame);
  const auto fov_a               = haven_binding::Field<"_FOV", float>(source_frame);
  const auto fov_b               = haven_binding::Field<"_FOV", float>(target_frame);
  const auto orthographic_a      = haven_binding::Field<"_orthographic", bool>(source_frame);
  const auto orthographic_b      = haven_binding::Field<"_orthographic", bool>(target_frame);
  const auto orthographic_result = haven_binding::Field<"_orthographic", bool>(result);
  if (!position_observed || !rotation_a || !rotation_b || !fov_a || !fov_b || !orthographic_a || !orthographic_b
      || !orthographic_result)
    return;
  auto       position = position_observed.value;
  const auto ar = rotation_a.value, br = rotation_b.value;
  const auto af = fov_a.value, bf = fov_b.value;
  const auto rotation_dot           = ar.x * br.x + ar.y * br.y + ar.z * br.z + ar.w * br.w;
  const auto gap                    = std::abs(source_radius - target_radius);
  const auto rotation_length        = ar.x * ar.x + ar.y * ar.y + ar.z * ar.z + ar.w * ar.w;
  const auto target_rotation_length = br.x * br.x + br.y * br.y + br.z * br.z + br.w * br.w;
  // Qualify the same-facing, radially oriented perspective orbits: unit rotations
  // that agree up to sign (|dot| = 1) and one field of view. Only then does the camera's back axis widen the orbit.
  // Preserve native output when a client changes that geometry or camera mode.
  if (!HavenFinite(rotation_length, target_rotation_length, rotation_dot, af, bf)
      || std::abs(rotation_length - 1.0f) > 0.0001f || std::abs(target_rotation_length - 1.0f) > 0.0001f
      || std::abs(std::abs(rotation_dot) - 1.0f) > 0.0001f || af <= 0.0f || std::abs(af - bf) > 0.001f
      || orthographic_a.value || orthographic_b.value || orthographic_result.value)
    return;

  // Interior endpoints may pan their own pivots independently. Native blending already preserves that
  // interpolated anchor; the shared radial axis lets us extend zoom without requiring coincident origins.

  // Water belongs to the qualified Haven scene, independently of curve shape or requested zoom expansion.
  const bool expanded = std::isfinite(max_zoom) && max_zoom > std::max(source_radius, target_radius);
  if (!interior)
    if (auto* visuals = HavenVisuals())
      visuals->Apply(expanded, hidden);
  if (!expanded && !station_controls)
    return;

  const auto curve_ratio   = curve->TryCall<"Evaluate", float(float)>(ratio);
  const auto curve_minimum = curve->TryCall<"Evaluate", float(float)>(minimum);
  const auto curve_maximum = curve->TryCall<"Evaluate", float(float)>(maximum);
  if (!curve_ratio || !curve_minimum || !curve_maximum)
    return;
  const auto at_ratio = curve_ratio.value, at_minimum = curve_minimum.value, at_maximum = curve_maximum.value;
  if (!HavenFinite(at_ratio, at_minimum, at_maximum))
    return;
  // Weights run from 0 at the inner orbit to 1 at the outer one, whichever way the blend goes. outer_weight and
  // inner_weight are the curve at the soft limits, where the native zoom stops; progress is how far the current
  // ratio is between them. The extra distance grows with progress up to max_zoom - native_outer at the outer stop,
  // and never takes the camera past max_zoom.
  const bool source_is_far = source_radius > target_radius;
  const auto outer_weight =
      source_is_far ? 1.0f - std::clamp(at_minimum, 0.0f, 1.0f) : std::clamp(at_maximum, 0.0f, 1.0f);
  const auto inner_weight =
      source_is_far ? 1.0f - std::clamp(at_maximum, 0.0f, 1.0f) : std::clamp(at_minimum, 0.0f, 1.0f);
  if (outer_weight <= inner_weight)
    return;
  const auto weight       = source_is_far ? 1.0 - std::clamp(at_ratio, 0.0f, 1.0f) : std::clamp(at_ratio, 0.0f, 1.0f);
  const auto inner_radius = std::min(source_radius, target_radius);
  const auto native_outer = inner_radius + gap * outer_weight;
  const auto native_distance = inner_radius + gap * weight;
  const auto progress        = std::clamp((weight - inner_weight) / (outer_weight - inner_weight), 0.0, 1.0);
  const auto extra = expanded ? std::min(max_zoom - native_distance, (max_zoom - native_outer) * progress) : 0.0;
  if (std::isfinite(extra) && extra > 0) {
    // Preserve native pivot interpolation and pan offsets by moving only along the shared camera back axis.
    position.x += static_cast<float>(-2.0 * (ar.x * ar.z + ar.w * ar.y) * extra);
    position.y += static_cast<float>(-2.0 * (ar.y * ar.z - ar.w * ar.x) * extra);
    position.z += static_cast<float>((2.0 * (ar.x * ar.x + ar.y * ar.y) - 1.0) * extra);
    const auto clip_observed = haven_binding::Field<"_farPlane", float>(result);
    if (!clip_observed || !std::isfinite(clip_observed.value) || clip_observed.value <= 0)
      return;
    const auto clip = clip_observed.value + static_cast<float>(extra);
    if (!HavenFinite(position.x, position.y, position.z, clip))
      return;
    result->SetPosition(position);
    result->SetFarPlane(clip);
    static std::array<bool, 2> reported{};
    if (!std::exchange(reported[interior ? 1 : 0], true))
      spdlog::info("[{}] expanded native outer distance {} to maximum {}", interior ? "InteriorZoom" : "HavenZoom",
                   native_outer, max_zoom);
  }
  if (station_controls && std::isfinite(extra) && haven_binding::Field<"_rotation", unity::Quaternion>(result))
    ApplyStationCamera(_this, result, position, ar, static_cast<float>(native_distance + std::max(0.0, extra)));
}

// --- Help history ---

void ReverseHavenRecords(il2cpp::List<Il2CppObject*>* records)
{
  if (!records)
    return;
  auto owner = il2cpp::GcHandle::Strong(records);
  if (!owner)
    return;
  const auto count = records->TryCall<"get_Count", int32_t>();
  if (!count || count.value <= 1)
    return;
  // Preserve the source's complete snapshot before the first managed setter.
  // A failed getter is unavailable data, never a null record to publish.
  std::vector<il2cpp::GcHandle> items;
  items.reserve(count.value);
  for (int32_t i = 0; i < count.value; ++i) {
    const auto observed = records->TryCall<"get_Item", Il2CppObject*(int32_t)>(i);
    if (!observed)
      return;
    auto item = il2cpp::GcHandle::Strong(observed.value);
    if (observed.value && (!item || item.Get() != observed.value))
      return;
    items.push_back(std::move(item));
  }
  for (int32_t i = 0; i < count.value; ++i)
    if (!records->TryCall<"set_Item", void(int32_t, Il2CppObject*)>(i, items[count.value - i - 1].Get()))
      return; // Like the source, retain native delivery after a setter failure.
}

void PlanetaryHelpHistoryContext_ApplyRecords_Hook(auto original, PlanetaryHelpHistoryContext* _this,
                                                   il2cpp::List<Il2CppObject*>* records)
{
  if (Config::Get().ui.reverse_haven_history)
    ReverseHavenRecords(records);
  original(_this, records);
}

// --- Building name ---

// The action arc while it shows a selected building's actions, not Confirm and Cancel for one being placed. Weak:
// Unity owns the widget.
auto& haven_actions_widget = *new il2cpp::GcHandle;
// The selected building's level badge, and the building it was found for. Weak: Unity pools the badges.
auto&   haven_level_badge          = *new il2cpp::GcHandle;
int64_t haven_level_badge_building = 0;
// The label added to the action arc. Unity destroys it with the arc; it is then built again. Never destroyed here:
// freeing a GC handle in a static destructor can run after the runtime has shut down.
auto& haven_name_label = *new il2cpp::GcHandle;
// The building the label names, or 0 while it is hidden.
int64_t haven_named_building = 0;
// The localized name's identifier, such as "x_name_{0}", and category, read once from Haven's locale settings.
std::string haven_name_identifier, haven_name_category;
// Which text of the arc the label's font was taken from, and where its backing came from, for the log.
std::string_view haven_name_font_source;
std::string      haven_name_backing_source;

// The building's name as Haven's screens show it, in the player's language, or its spec's English name when that
// cannot be built.
std::string HavenBuildingName(PlanetaryBaseBuildingData* building)
{
  if (haven_name_identifier.empty())
    for (auto* value : il2cpp::Items(unity::FindObjectsOfTypeAll<PlanetaryBaseLocaleSettings>())) {
      auto* settings = value ? value->As<PlanetaryBaseLocaleSettings>() : nullptr;
      if (auto* name = settings ? settings->PlanetaryBaseModuleNameContext() : nullptr) {
        haven_name_identifier = name->Identifier();
        haven_name_category   = name->Category();
        break;
      }
    }
  auto*      spec     = building->Spec();
  const auto fallback = spec ? spec->BuildingName() : std::string();
  if (const auto slot = haven_name_identifier.find("{0}"); slot != std::string::npos) {
    // The template is filled with the building's spec id, or with its internal name.
    const auto                                  spec_id      = building->SpecId();
    const std::pair<Il2CppObject*, std::string> candidates[] = {
        {il2cpp::Box(spec_id), std::to_string(spec_id)},
        {fallback.empty() ? nullptr : reinterpret_cast<Il2CppObject*>(il2cpp::NewString(fallback)), fallback}};
    for (const auto& [parameter, text] : candidates) {
      if (!parameter)
        continue;
      auto name = LocaleUtilities::Localize(haven_name_identifier, haven_name_category, parameter);
      // An unknown identifier localizes to itself.
      auto key = haven_name_identifier;
      key.replace(slot, 3, text);
      if (!name.empty() && name != key) {
        static bool shown = false;
        if (!std::exchange(shown, true))
          spdlog::info("[HavenBuildingName] showing \"{}\" from \"{}\" in \"{}\" with {}, font from {}, {}", name,
                       haven_name_identifier, haven_name_category, text, haven_name_font_source,
                       haven_name_backing_source);
        return name;
      }
    }
  }
  static bool reported = false;
  if (!std::exchange(reported, true))
    spdlog::info("[HavenBuildingName] could not localize names from \"{}\" in \"{}\"; showing internal names",
                 haven_name_identifier, haven_name_category);
  return fallback;
}

unity::Transform* HavenTransformOf(il2cpp::Object* component)
{
  auto* as_component = component ? component->As<unity::Component>() : nullptr;
  return as_component ? as_component->transform() : nullptr;
}

unity::TMP_Text* HavenNameLabel()
{
  auto* label = haven_name_label.Get<unity::TMP_Text>();
  return unity::Alive(label) ? label : nullptr;
}

void HideHavenBuildingName()
{
  auto* label  = HavenNameLabel();
  auto* object = label ? label->ParentObject() : nullptr;
  if (object && object->activeSelf())
    object->SetActive(false);
  haven_named_building = 0;
}

// The first text with a font under a part of the arc, inactive ones included.
unity::TMP_Text* HavenTextWithFont(unity::GameObject* object)
{
  for (auto* text : il2cpp::Items(object ? object->GetComponentsInChildren<unity::TMP_Text>(true) : nullptr))
    if (text && text->font())
      return text;
  return nullptr;
}

// The text whose look the name copies: the Details button's own text, else any text under the arc's buttons or the
// arc itself. Sets the source for the log, and `owner` to the button or arc the text was found under.
unity::TMP_Text* HavenNameStyle(PlanetaryActionsWidget* widget, unity::RectTransform* menu, unity::Transform*& owner)
{
  auto* detail = widget->buttonDetail();
  auto* source = detail ? detail->mainText() : nullptr;
  auto* target = unity::Alive(source) ? source->Target() : nullptr;
  auto* style  = target ? target->As<unity::TMP_Text>() : nullptr;
  if (style && style->font()) {
    haven_name_font_source = "Details text";
    owner                  = HavenTransformOf(detail);
    return style;
  }
  const std::pair<GenericButtonWidget*, std::string_view> buttons[] = {
      {detail, "Details children"},
      {widget->buttonUpgrade(), "Upgrade children"},
      {widget->buttonRetrieve(), "Retrieve children"},
      {widget->buttonDismantle(), "Dismantle children"},
      {widget->buttonHelpHistory(), "History children"}};
  for (const auto& [button, name] : buttons) {
    auto* transform = HavenTransformOf(button);
    if (auto* text = HavenTextWithFont(transform ? transform->gameObject() : nullptr)) {
      haven_name_font_source = name;
      owner                  = transform;
      return text;
    }
  }
  if (auto* text = HavenTextWithFont(menu->gameObject())) {
    haven_name_font_source = "menu children";
    owner                  = menu;
    return text;
  }
  return nullptr;
}

// The sliced image with a sprite on `object`, such as the rounded pill behind a button's text.
unity::Image* HavenPill(unity::Transform* object)
{
  auto* target = unity::Alive(object) ? object->gameObject() : nullptr;
  auto* image  = unity::Alive(target) ? target->GetComponent<unity::Image>() : nullptr;
  auto* sprite = image ? image->overrideSprite() : nullptr;
  if (image && !sprite)
    sprite = image->sprite();
  return sprite && image->type() == unity::Image::Type::Sliced ? image : nullptr;
}

// The pill behind the text: on the text's parents up to `owner`, or on their siblings. Only sliced images count, so
// a button's icon is never taken for it.
unity::Image* HavenPillBehind(unity::TMP_Text* text, unity::Transform* owner)
{
  for (auto* at = text->transform(); at; at = at == owner ? nullptr : at->parent()) {
    if (auto* pill = HavenPill(at))
      return pill;
    if (at == owner)
      break;
    if (auto* parent = at->parent())
      for (auto* sibling : parent->Children())
        if (auto* pill = sibling != at ? HavenPill(sibling) : nullptr)
          return pill;
  }
  return nullptr;
}

// The backing behind the name: a copy of the pill behind the arc's button text, or a plain dark panel.
void AddHavenNameBacking(unity::GameObject* object, unity::Image* pill)
{
  auto* image = object->AddComponent<unity::Image>();
  if (!image)
    return;
  image->SetRaycastTarget(false);
  auto* sprite = pill ? pill->overrideSprite() : nullptr;
  if (pill && !sprite)
    sprite = pill->sprite();
  if (!sprite || sprite->pixelsPerUnit() <= 0) {
    image->SetColor({0.02f, 0.05f, 0.08f, 0.75f});
    haven_name_backing_source = "plain backing";
    return;
  }
  image->SetColor(pill->Get<"color", unity::Color>());
  image->SetSprite(sprite);
  image->SetType(unity::Image::Type::Sliced);
  // Sliced borders are drawn at the sprite's pixel density; normalizing it to 100 keeps the corners the same size
  // whatever the artwork's density is.
  image->SetPixelsPerUnitMultiplier(100 / sprite->pixelsPerUnit());
  haven_name_backing_source = fmt::format("pill from {}", haven_name_font_source);
}

// The name, under the arc so it follows the building and the arc's own fading: a backing like the buttons' pills,
// holding text drawn like the arc's button text a size larger. Returns the text. Null while that text is not up yet;
// the next frame tries again.
unity::TMP_Text* CreateHavenNameLabel(PlanetaryActionsWidget* widget, unity::RectTransform* menu)
{
  unity::Transform* owner = nullptr;
  auto*             style = HavenNameStyle(widget, menu, owner);
  auto*             font  = style ? style->font() : nullptr;
  if (!font) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::info("[HavenBuildingName] no text with a font under the Details, Upgrade, Retrieve, Dismantle or "
                   "History buttons, or the arc itself; no name shown");
    return nullptr;
  }

  // A failed build can be retried on the next frame. Release both an unparented
  // child and its panel unless we have a live, rooted label to publish.
  struct PendingPanel {
    il2cpp::GcHandle panel, part;
    bool             published = false;
    ~PendingPanel()
    {
      if (published)
        return;
      if (auto* child = part.Get<unity::GameObject>(); unity::Alive(child))
        unity::Destroy(child);
      if (auto* root = panel.Get<unity::GameObject>(); unity::Alive(root))
        unity::Destroy(root);
    }
  } pending;
  auto& panel      = pending.panel;
  auto& part       = pending.part;
  auto* panel_rect = unity::CreateUiObject("CommunityMod_HavenBuildingName", menu, panel);
  if (!panel_rect || !panel)
    return nullptr;
  AddHavenNameBacking(panel.Get<unity::GameObject>(), HavenPillBehind(style, owner));
  auto* rect  = unity::CreateUiObject("Name", panel_rect, part);
  auto* label = rect && part ? part.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!label)
    return nullptr;
  // The text fills the backing.
  rect->Place({0, 0}, {1, 1}, {0.5f, 0.5f}, {0, 0}, {0, 0});
  part.Get<unity::GameObject>()->SetActive(true);
  label->SetFont(font);
  // The material carries the outline that keeps the text readable over the map.
  if (auto* material = style->fontSharedMaterial())
    label->SetFontSharedMaterial(material);
  label->SetFontSize(style->fontSize() * 1.25f);
  label->SetColor(style->Get<"color", unity::Color>());
  label->SetAlignment(unity::TMP_Text::Alignment::Center);
  // One line, running past its box sideways rather than wrapping onto the buttons or being cut.
  label->SetEnableWordWrapping(false);
  label->SetOverflowMode(unity::TMP_Text::Overflow::Overflow);
  label->SetRaycastTarget(false);
  haven_name_label = il2cpp::GcHandle::Strong(label);
  if (!haven_name_label)
    return nullptr;
  pending.published    = true;
  haven_named_building = 0;
  return label;
}

// --- Level badge ---

// The level badge shown for `building`, or null. Remembered between frames; looked up again when the building changes
// or the pooled badge is bound to another one.
StationFloatyDetailsWidget* HavenLevelBadge(int64_t building)
{
  auto* badge = haven_level_badge_building == building ? haven_level_badge.Get<StationFloatyDetailsWidget>() : nullptr;
  auto* context = unity::Alive(badge) ? badge->Context() : nullptr;
  auto* details = context ? context->As<PlanetaryFloatyDetailsContext>() : nullptr;
  if (details && details->BuildingId() == building && badge->isActiveAndEnabled())
    return badge;

  haven_level_badge.Reset();
  haven_level_badge_building = building;
  for (auto* widget : unity::Instances<StationFloatyDetailsWidget>()) {
    auto* bound     = widget->Context();
    auto* planetary = bound ? bound->As<PlanetaryFloatyDetailsContext>() : nullptr;
    if (planetary && planetary->BuildingId() == building && widget->isActiveAndEnabled()) {
      haven_level_badge = il2cpp::GcHandle::Weak(widget);
      return widget;
    }
  }
  return nullptr;
}

// The badge's rectangle in `menu`'s local space, from its pivot, as {left, bottom, right, top}. The badge and the arc
// can be on different canvases, so those points go through the screen.
std::optional<std::array<float, 4>> HavenBadgeBox(StationFloatyDetailsWidget* badge, unity::RectTransform* menu)
{
  auto* own  = HavenTransformOf(badge);
  auto* rect = own ? own->As<unity::RectTransform>() : nullptr;
  if (!rect)
    return std::nullopt;
  auto bounds = rect->rect();
  // A badge laid out by its children has no size of its own; its level text has.
  if (bounds.width < 1 || bounds.height < 1) {
    auto* label  = badge->levelLabel();
    auto* target = unity::Alive(label) ? label->Target() : nullptr;
    auto* text   = HavenTransformOf(target);
    if (auto* text_rect = text ? text->As<unity::RectTransform>() : nullptr) {
      rect   = text_rect;
      bounds = rect->rect();
    }
  }
  auto*       badge_canvas = unity::RootCanvasOf(rect);
  auto*       menu_canvas  = unity::RootCanvasOf(menu);
  const bool  same_canvas  = badge_canvas == menu_canvas;
  static bool reported     = false;
  if (!std::exchange(reported, true))
    spdlog::info("[HavenBuildingName] found the level badge ({}x{}) {}", bounds.width, bounds.height,
                 same_canvas ? "on the arc's canvas"
                             : fmt::format("on another canvas (mode {}, arc's mode {}); converting through the screen",
                                           badge_canvas ? static_cast<int32_t>(badge_canvas->renderMode()) : -1,
                                           menu_canvas ? static_cast<int32_t>(menu_canvas->renderMode()) : -1));
  auto* badge_camera = unity::CanvasCamera(badge_canvas);
  auto* menu_camera  = unity::CanvasCamera(menu_canvas);

  std::array<float, 4> box{};
  bool                 first = true;
  for (const auto [x, y] :
       {std::pair{bounds.x, bounds.y}, std::pair{bounds.x + bounds.width, bounds.y},
        std::pair{bounds.x, bounds.y + bounds.height}, std::pair{bounds.x + bounds.width, bounds.y + bounds.height}}) {
    const auto     world = rect->TransformPoint({x, y, 0});
    unity::Vector2 at;
    if (same_canvas) {
      const auto local = menu->InverseTransformPoint(world);
      at               = {local.x, local.y};
    } else if (const auto local = unity::RectTransformUtility::ScreenPointToLocalPointInRectangle(
                   menu, unity::RectTransformUtility::WorldToScreenPoint(badge_camera, world), menu_camera)) {
      at = *local;
    } else {
      return std::nullopt;
    }
    box   = first ? std::array{at.x, at.y, at.x, at.y}
                  : std::array{std::min(box[0], at.x), std::min(box[1], at.y), std::max(box[2], at.x),
                               std::max(box[3], at.y)};
    first = false;
  }
  return box;
}

// --- Frame ---

void HavenBuildingNameFrame()
{
  auto* widget =
      Config::Get().ui.show_haven_building_name ? haven_actions_widget.Get<PlanetaryActionsWidget>() : nullptr;
  if (!unity::Alive(widget))
    widget = nullptr;
  auto* building = widget && widget->isShowing() ? widget->cachedBuildingData() : nullptr;
  auto* menu     = building ? widget->transformActionMenu() : nullptr;
  if (!building || !unity::Alive(menu)) {
    HideHavenBuildingName();
    return;
  }

  // The arc opens upward: the name is centred over its buttons, just above the highest one.
  float left = 0, right = 0, top = 0, button_height = 0;
  bool  found = false;
  for (auto* button : {widget->buttonUpgrade(), widget->buttonRetrieve(), widget->buttonDismantle(),
                       widget->buttonDetail(), widget->buttonHelpHistory()}) {
    auto* transform = HavenTransformOf(button);
    auto* object    = transform ? transform->gameObject() : nullptr;
    if (!object || !object->activeInHierarchy())
      continue;
    const auto at = menu->InverseTransformPoint(transform->TransformPoint({0, 0, 0}));
    if (auto* rect = transform->As<unity::RectTransform>())
      button_height = std::max(button_height, rect->rect().height);
    left  = found ? std::min(left, at.x) : at.x;
    right = found ? std::max(right, at.x) : at.x;
    top   = found ? std::max(top, at.y) : at.y;
    found = true;
  }
  if (!found) {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::info("[HavenBuildingName] no button of the action arc is active; no name shown");
  }
  auto* label = found ? HavenNameLabel() : nullptr;
  if (found && !label)
    label = CreateHavenNameLabel(widget, menu);
  auto* object = label ? label->ParentObject() : nullptr;
  auto* own    = object ? object->transform() : nullptr;
  auto* rect   = own ? own->As<unity::RectTransform>() : nullptr;
  if (!object || !rect) {
    HideHavenBuildingName();
    return;
  }

  if (const auto id = building->BuildingId(); id != haven_named_building) {
    haven_named_building = id;
    const auto name      = HavenBuildingName(building);
    label->SetText(name);
    object->SetActive(!name.empty());
  }

  // The backing is anchored to the middle of the arc's rectangle; the points above are from its pivot. Its pivot is
  // its bottom centre, a small gap above the highest button's top edge, so it grows upward. It fits the name with
  // some padding, on one line.
  const auto font_size = label->fontSize();
  const auto gap       = 0.25f * font_size;
  // A font size of padding each side keeps the text clear of the pill's rounded ends.
  const auto width  = label->preferredWidth() + 2.0f * font_size;
  const auto height = 1.9f * font_size;
  const auto centre = (left + right) / 2;
  auto       bottom = top + button_height / 2 + gap;
  // Above the building's level badge too, where the two would overlap.
  auto* badge = HavenLevelBadge(building->BuildingId());
  if (const auto box = badge ? HavenBadgeBox(badge, menu) : std::nullopt) {
    const auto [badge_left, badge_bottom, badge_right, badge_top] = *box;
    if (badge_left < centre + width / 2 && badge_right > centre - width / 2 && badge_bottom < bottom + height
        && badge_top > bottom)
      bottom = badge_top + gap;
  } else {
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::info("[HavenBuildingName] {}; the name may cover it",
                   badge ? "could not place the level badge on the arc's canvas"
                         : "found no active level badge for the selected building");
  }
  const auto bounds = menu->rect();
  rect->Place({0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.0f}, {width, height},
              {centre - (bounds.x + bounds.width / 2), bottom - (bounds.y + bounds.height / 2)});
}

void PlanetaryActionsWidget_ShowActionMenu_Hook(auto original, PlanetaryActionsWidget* _this,
                                                PlanetaryBaseBuildingData* buildingData, Il2CppObject* moduleVisual,
                                                PlanetaryActionMenuMode menuMode, Il2CppDelegate* OnConfirm,
                                                Il2CppDelegate* OnDenied)
{
  original(_this, buildingData, moduleVisual, menuMode, OnConfirm, OnDenied);
  // While a building is being placed, the arc holds Confirm and Cancel instead.
  haven_actions_widget =
      menuMode == PlanetaryActionMenuMode::Selection ? il2cpp::GcHandle::Weak(_this) : il2cpp::GcHandle();
}

void PlanetaryActionsWidget_HideActionMenu_Hook(auto original, PlanetaryActionsWidget* _this)
{
  original(_this);
  if (haven_actions_widget.Get() == _this)
    haven_actions_widget.Reset();
}

bool InstallHavenBuildingName()
{
  il2cpp::HookSet hooks("HavenBuildingName");
  IL2CPP_STAGE(
      hooks,
      PlanetaryActionsWidget::Class::Method<void(PlanetaryBaseBuildingData*, Il2CppObject*, PlanetaryActionMenuMode,
                                                 Il2CppDelegate*, Il2CppDelegate*)>("ShowActionMenu"),
      PlanetaryActionsWidget_ShowActionMenu_Hook);
  IL2CPP_STAGE(hooks, PlanetaryActionsWidget::Class::Method<void()>("HideActionMenu"),
               PlanetaryActionsWidget_HideActionMenu_Hook);
  return hooks.Commit();
}

bool InstallHavenZoom()
{
  if (!unity::Time::FrameCountAvailable()
      || !haven_orbit_binding::Starbase::Class::Method<bool()>("get_AreInitialVisualsReady")) {
    spdlog::warn("[HavenZoom] visual lifecycle readiness unavailable; keeping native camera");
    return false;
  }
  if (!EnsureCameraBlendZoom())
    return false;
  il2cpp::HookSet hooks("HavenZoom");
  IL2CPP_STAGE(hooks, haven_orbit_binding::Starbase::Class::Method<void()>("ResetInitialVisualLoadState"),
               PlanetaryStarbaseManager_ResetInitialVisualLoadState_Hook);
  IL2CPP_STAGE(hooks, haven_orbit_binding::Starbase::Class::Method<void()>("ClearMapModuleVisualState"),
               PlanetaryStarbaseManager_ClearMapModuleVisualState_Hook);
  IL2CPP_STAGE(hooks, HavenAssetLodStreaming::Method<void(unity::GameObject*)>("RefreshMeshAndMaterial"),
               AssetLODStreaming_RefreshMeshAndMaterial_Hook);
  haven_zoom_installed = hooks.Commit();
  return haven_zoom_installed;
}

bool InstallHavenHistory()
{
  il2cpp::HookSet hooks("HavenHistory");
  IL2CPP_STAGE(hooks, PlanetaryHelpHistoryContext::Class::Method("ApplyRecords", 1),
               PlanetaryHelpHistoryContext_ApplyRecords_Hook);
  return hooks.Commit();
}
} // namespace

void ApplyStationInteriorPan(OrbitFrameProvider* provider)
{
  const auto& state = StationCamera();
  if (state.view.yaw == 0 || !provider)
    return;

  auto* blend = state.blend.Get<BlendFrameProvider>();
  if (!blend)
    return;
  const auto source = haven_binding::Field<"_sourceFrameProvider", FrameProvider*>(blend);
  const auto target = haven_binding::Field<"_targetFrameProvider", FrameProvider*>(blend);
  if (!source || !target || (provider != source.value && provider != target.value))
    return;

  auto* orbit = static_cast<AbstractOrbitFrameProvider*>(provider);
  const auto delta = haven_binding::Field<"_targetOffsetDelta", unity::Vector3>(orbit);
  if (!delta || !HavenFinite(delta.value.x, delta.value.y, delta.value.z)
      || (delta.value.x == 0 && delta.value.z == 0))
    return;

  const auto frame = unity::Time::frameCount();
  if (frame < state.frame || frame - state.frame > 1 || !StationCameraEnabled() || !InStationInterior()
      || !IsCurrentProvider(blend))
    return;

  const auto driver = haven_binding::Field<"_targetOffsetDriver", PanDriver*>(orbit);
  const auto alive = driver ? unity::TryAlive(driver.value) : il2cpp::CallResult<bool>{};
  if (!alive || !alive.value || driver.value->plane() != PanDriver::Plane::XZ)
    return;

  // The live driver just supplied a fresh delta. Use the heading of the last displayed view
  // before native frame generation applies it to the pivot, with the game's own pan limits.
  const auto rotated = state.view.PanDelta(delta.value);
  if (HavenFinite(rotated.x, rotated.z))
    orbit->SetTargetOffsetDelta(rotated);
}

void ResetStationInteriorCamera()
{ StationCamera() = {}; }

void UpdateStationInteriorCamera()
{
  if (StationCamera().blend && (!StationCameraEnabled() || !InStationInterior()))
    ResetStationInteriorCamera();
}

bool EnsureCameraBlendZoom()
{
  static const bool installed = [] {
    il2cpp::HookSet hooks("CameraBlendZoom");
    IL2CPP_STAGE(hooks, BlendFrameProvider::Class::Method<void(unity::Camera*)>("UpdateCameraFrame"),
                 BlendFrameProvider_UpdateCameraFrame_Hook);
    return hooks.Commit();
  }();
  return installed;
}

std::optional<bool> HavenCardEscape()
{
  // Both the player's and a visited map use this selection owner. Never clear the map
  // behind a detail sheet or interrupt the game's place/move/cancel flow.
  if (ShortcutOverlayOpen())
    return false;
  auto* starbase = haven_orbit_binding::Starbase::Existing();
  if (!unity::Alive(starbase))
    return std::nullopt;
  auto placement = starbase->TryCall<"get_HasActivePlacement", bool>();
  auto selected  = starbase->TryCall<"get_CurrentSelectedBuildingId", int64_t>();
  if (!placement || !selected)
    return false;
  switch (store_input::RouteEscape(false, placement.value, selected.value > 0)) {
    case store_input::Escape::Native:
      return false;
    case store_input::Escape::Exit:
      return std::nullopt;
    case store_input::Escape::Selection:
      return bool(starbase->TryCall<"ClearSelection", void()>());
  }
  return std::nullopt;
}

const Feature kHavenZoom{"HavenZoom", &Config::Patches::havenzoomhooks, InstallHavenZoom, HavenVisualsFrame};
const Feature kHavenHistory{"HavenHistory", &Config::Patches::havenhistoryhooks, InstallHavenHistory};
const Feature kHavenBuildingName{"HavenBuildingName", &Config::Patches::havenbuildingnamehooks,
                                 InstallHavenBuildingName, HavenBuildingNameFrame};
