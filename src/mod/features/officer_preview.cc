// [graphics] officer_preview_controls: officer turntable and bounded native showcase camera controls.
#include "config.h"
#include "features/features.h"
#include "features/officer_preview_state.h"
#include "features/officer_preview_ui.h"
#include "frame.h"

#include "game/officer_showcase.h"
#include "game/ui_pointer.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/application.h>
#include <unity/input.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <utility>

namespace
{
constexpr float kOfficerCameraYawLimit       = 70.f;
constexpr float kOfficerCameraMinRadiusScale = .55f;
constexpr float kOfficerCameraMaxRadiusScale = 1.60f;

struct OfficerPreviewState {
  il2cpp::GcHandle                  board, model, transform, wheel_provider;
  officer_preview::View             view;
  officer_preview::Gesture          gesture;
  officer_preview::OfficerPreviewUi ui;
  officer_preview::UiRetry          ui_retry;
  unity::Vector3                    base_euler{}, applied_euler{};
  bool        rotation_edited = false, resolve_pending = true, apply_pending = false;
  uint32_t    trace_flags    = 0;
  int32_t     zoom_frame     = -1;
  uint32_t    wheel_samples  = 0;
  float       wheel_expected = 0;
  bool        wheel_pending  = false;
  std::string blocked_name;
};
OfficerPreviewState& OfficerPreview()
{
  static auto* state = new OfficerPreviewState;
  return *state;
}
bool OfficerLogging()
{ return Config::Get().graphics.officer_preview_logging; }
void OfficerTraceOnce(uint32_t flag, const char* message)
{
  if (!OfficerLogging())
    return;
  auto& state = OfficerPreview();
  if (!(state.trace_flags & flag)) {
    state.trace_flags |= flag;
    spdlog::info("[OfficerPreviewControls] {}", message);
  }
}
bool OfficerFinite(unity::Vector3 v)
{ return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
bool OfficerAnglesEqual(unity::Vector3 a, unity::Vector3 b)
{
  return std::abs(std::remainder(a.x - b.x, 360.f)) < .01f && std::abs(std::remainder(a.y - b.y, 360.f)) < .01f
         && std::abs(std::remainder(a.z - b.z, 360.f)) < .01f;
}
void RestoreOfficerModel()
{
  auto& state     = OfficerPreview();
  auto* transform = state.transform.Get<unity::Transform>();
  if (state.rotation_edited && unity::Alive(transform)) {
    const auto current = transform->TryLocalEulerAngles();
    if (current && OfficerAnglesEqual(current.value, state.applied_euler))
      transform->TrySetLocalEulerAngles(state.base_euler);
    state.apply_pending = true;
  }
  state.rotation_edited = false;
}
bool OfficerStageActive()
{
  if (!FrameDeliveryAvailable() || ModSessionSuspended() || !Config::Get().graphics.officer_preview_controls
      || Hub::CurrentSection() != SectionID::OfficerShowcase)
    return false;
  auto* board = OfficerPreview().board.Get<OfficerShowcaseStoryboard>();
  if (!unity::Alive(board) || !board->isActiveAndEnabled())
    return false;
  const auto flat = board->TryIs2D(), current = board->TryDirectorOwnsStoryboard();
  return flat && !flat.value && current && current.value;
}

// Custody survives the object-free feature reset until a live camera callback can drain it.
struct OfficerBackgroundState {
  il2cpp::GcHandle          camera, controller;
  unity::Camera::ClearFlags baseline = unity::Camera::ClearFlags::Depth;
  uint64_t                  epoch    = 0;
  bool                      updating = false;
};
OfficerBackgroundState& OfficerBackground()
{
  static auto* state = new OfficerBackgroundState;
  return *state;
}
bool RestoreOfficerBackground()
{
  auto& state  = OfficerBackground();
  auto* camera = state.camera.Get<unity::Camera>();
  if (!camera)
    return true;
  const auto alive = unity::TryAlive(camera);
  if (!alive)
    return false;
  if (alive.value) {
    const auto flags = camera->TryCall<"get_clearFlags", unity::Camera::ClearFlags()>();
    if (!flags)
      return false;
    // Another writer owns a different value. Only undo the value this experiment applied.
    if (flags.value == unity::Camera::ClearFlags::SolidColor) {
      if (!camera->TryCall<"set_clearFlags", void(unity::Camera::ClearFlags)>(state.baseline))
        return false;
      const auto restored = camera->TryCall<"get_clearFlags", unity::Camera::ClearFlags()>();
      if (!restored || restored.value == unity::Camera::ClearFlags::SolidColor)
        return false;
    }
  }
  state.camera.Reset();
  state.controller.Reset();
  return true;
}
void CameraController_UpdateProviders_OfficerBackground_Hook(auto original, CameraController* _this)
{
  auto  controller = il2cpp::GcHandle::Strong(_this);
  auto& clear      = OfficerBackground();
  if (clear.updating || (MonoSingleton<CameraController>::Existing() != _this && clear.controller.Get() != _this)) {
    original(_this);
    return;
  }
  struct UpdateScope {
    OfficerBackgroundState& state;
    ~UpdateScope()
    { state.updating = false; }
  } scope{clear};
  clear.updating   = true;
  const auto epoch = clear.epoch;
  // Cleanup precedes every eligibility guard and native update, including reload and other sections.
  const bool restored = RestoreOfficerBackground();
  original(_this);
  if (!restored) {
    OfficerTraceOnce(1u << 18, "officer background cleanup pending; further overrides skipped");
    return;
  }
  if (epoch != clear.epoch || !unity::Alive(controller.Get()) || !OfficerStageActive()
      || MonoSingleton<CameraController>::Existing() != controller.Get())
    return;
  auto       board = il2cpp::GcHandle::Strong(OfficerPreview().board.Get());
  const auto orbit = officer_showcase_binding::NativeOrbit(board.Get<OfficerShowcaseStoryboard>());
  if (orbit.state != officer_showcase_binding::NativeOrbitState::kReady)
    return;
  const auto primary = officer_showcase_binding::PrimaryCamera();
  auto       camera  = il2cpp::GcHandle::Strong(primary ? primary.value : nullptr);
  if (!unity::Alive(camera.Get()))
    return;
  auto*      target = camera.Get<unity::Camera>();
  const auto flags  = target->TryCall<"get_clearFlags", unity::Camera::ClearFlags()>();
  if (!flags || (flags.value != unity::Camera::ClearFlags::Depth && flags.value != unity::Camera::ClearFlags::Nothing))
    return;
  clear.baseline   = flags.value;
  clear.camera     = std::move(camera);
  clear.controller = std::move(controller);
  const auto changed =
      target->TryCall<"set_clearFlags", void(unity::Camera::ClearFlags)>(unity::Camera::ClearFlags::SolidColor);
  const auto observed = target->TryCall<"get_clearFlags", unity::Camera::ClearFlags()>();
  if (changed && observed && observed.value == unity::Camera::ClearFlags::SolidColor) {
    OfficerTraceOnce(1u << 17, "officer background color clear active; native skybox/background color preserved");
    auto& state = OfficerPreview();
    if (OfficerLogging() && !(state.trace_flags & (1u << 19))) {
      state.trace_flags |= 1u << 19;
      const auto color = target->TryCall<"get_backgroundColor", unity::Color()>();
      if (color)
        spdlog::info("[OfficerPreviewControls] existing officer background RGBA=[{},{},{},{}]", color.value.r,
                     color.value.g, color.value.b, color.value.a);
    }
  }
}
bool ResolveOfficerModel()
{
  auto& state = OfficerPreview();
  if (!state.resolve_pending && unity::Alive(state.model.Get()) && unity::Alive(state.transform.Get()))
    return true;
  const auto observed = state.board.Get<OfficerShowcaseStoryboard>()->TryOfficer();
  auto       model    = il2cpp::GcHandle::Strong(observed ? observed.value : nullptr);
  if (!unity::Alive(model.Get()))
    return false;
  if (model.Get() != state.model.Get()) {
    RestoreOfficerModel();
    state.gesture.Cancel();
    auto       transform = il2cpp::GcHandle::Strong(model.Get<unity::GameObject>()->transform());
    const auto euler     = unity::Alive(transform.Get()) ? transform.Get<unity::Transform>()->TryLocalEulerAngles()
                                                         : il2cpp::CallResult<unity::Vector3>{};
    if (!euler || !OfficerFinite(euler.value))
      return false;
    state.base_euler    = euler.value;
    state.model         = std::move(model);
    state.transform     = std::move(transform);
    state.apply_pending = true;
    if (OfficerLogging())
      spdlog::info("[OfficerPreviewControls] officer turntable ready");
  }
  state.resolve_pending = false;
  return true;
}
void ApplyOfficerModel()
{
  auto& state     = OfficerPreview();
  auto* transform = state.transform.Get<unity::Transform>();
  if (!unity::Alive(transform))
    return;
  const auto current = transform->TryLocalEulerAngles();
  if (!current || !OfficerFinite(current.value))
    return;
  auto desired = state.base_euler;
  desired.y += state.view.yaw;
  if (!OfficerAnglesEqual(current.value, desired)) {
    if (!transform->TrySetLocalEulerAngles(desired))
      return;
    state.applied_euler   = desired;
    state.rotation_edited = !OfficerAnglesEqual(desired, state.base_euler);
  }
  state.apply_pending = false;
}
void ResetOfficerView(OfficerShowcaseViewController* owner)
{
  auto& state = OfficerPreview();
  if (!state.ui_retry.ready() || state.ui.owner() != owner || !OfficerStageActive())
    return;
  state.view          = {};
  state.apply_pending = true;
  state.gesture.Cancel();
}
void OfficerPreviewFrame()
{
  auto& state = OfficerPreview();
  if (!OfficerStageActive()) {
    RestoreOfficerModel();
    state.gesture.Cancel();
    state.ui.SetVisible(false);
    if (Hub::CurrentSection() != SectionID::OfficerShowcase || !Config::Get().graphics.officer_preview_controls) {
      state.view = {};
      state.model.Reset();
      state.transform.Reset();
    }
    return;
  }
  if (!ResolveOfficerModel()) {
    state.gesture.Cancel();
    state.ui.SetVisible(false);
    return;
  }
  const auto native       = officer_showcase_binding::NativeOrbit(state.board.Get<OfficerShowcaseStoryboard>());
  const auto native_state = static_cast<uint32_t>(native.state);
  if (OfficerLogging() && !(state.trace_flags & (1u << (8 + native_state)))) {
    state.trace_flags |= 1u << (8 + native_state);
    auto       provider = il2cpp::GcHandle::Strong(native.provider);
    const auto name = provider ? unity::TryName(provider.Get<il2cpp::Object>()) : il2cpp::CallResult<Il2CppString*>{};
    spdlog::info(
        "[OfficerPreviewControls] native orbit state={}, provider={}; stage-owned provider={}, pivot={}, target={}",
        native_state, name ? il2cpp::ToUtf8(name.value) : "<unavailable>", native.provider_owned, native.pivot_owned,
        native.target_owned);
  }
  const auto ui_now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  state.ui_retry.Tick(ui_now, [&] {
    auto* board = state.board.Get<OfficerShowcaseStoryboard>();
    if (!board)
      return officer_preview::UiAcquireResult::kNotReady;
    // The section director binds the same inventory context to the storyboard and its canvas.
    auto owner = il2cpp::GcHandle::Strong(
        ScreenManager::RegisteredController<OfficerShowcaseViewController, OfficerInventorySectionContext>(
            board->inventorySectionContext()));
    if (!owner)
      return officer_preview::UiAcquireResult::kNotReady;
    return state.ui.Ensure(owner.Get<OfficerShowcaseViewController>(), ResetOfficerView);
  });
  const auto focused = unity::Application::Class::TryCall<"get_isFocused", bool()>();
  const auto dialog  = ScreenManager::TryGetTopCanvas(2, true);
  const bool allowed = focused && focused.value && dialog && !dialog.value && !unity::Key::IsInputFocused();
  // A previous canvas can survive a spawn while the new showcase is still registering.
  state.ui.SetVisible(allowed && state.ui_retry.ready());
  if (!allowed) {
    state.gesture.Cancel();
    return;
  }
  const auto camera      = officer_showcase_binding::PrimaryCamera();
  auto       camera_root = il2cpp::GcHandle::Strong(camera ? camera.value : nullptr);
  const auto pointer     = unity::Input::TryMousePosition();
  if (!unity::Alive(camera_root.Get()) || !pointer || !unity::Input::PointerAvailable()) {
    state.gesture.Cancel();
    return;
  }
  const auto viewport = camera_root.Get<unity::Camera>()->TryScreenToViewport(pointer.value);
  const auto width    = camera_root.Get<unity::Camera>()->TryPixelWidth();
  if (!viewport || !width || width.value <= 0) {
    state.gesture.Cancel();
    return;
  }
  const auto top    = ui_pointer::TopObject();
  const bool inside = viewport.value.x >= 0 && viewport.value.x <= 1 && viewport.value.y >= 0 && viewport.value.y <= 1;
  const bool right_down = unity::Input::GetMouseButtonDown(1);
  if (OfficerLogging() && right_down && inside && top && top.value) {
    const auto name = unity::TryName(top.value.Get<il2cpp::Object>());
    const auto text = name ? il2cpp::ToUtf8(name.value) : std::string("<unavailable>");
    if (state.blocked_name != text) {
      state.blocked_name = text;
      spdlog::info("[OfficerPreviewControls] model press blocked by UI: {}", text);
    }
  }
  officer_preview::Input input;
  input.x          = pointer.value.x;
  input.y          = pointer.value.y;
  input.width      = static_cast<float>(width.value);
  input.now        = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  input.eligible   = inside && top && !top.value;
  input.left_held  = unity::Input::GetMouseButton(0);
  input.right_down = right_down;
  input.right_held = unity::Input::GetMouseButton(1);
  input.right_up   = unity::Input::GetMouseButtonUp(1);
  if (state.gesture.Tick(state.view, input))
    state.apply_pending = true;
  if (state.apply_pending)
    ApplyOfficerModel();
}
void OfficerShowcaseStoryboard_SpawnInstance_Hook(auto original, OfficerShowcaseStoryboard* _this,
                                                  unity::GameObject* prefab, OfficerShowcaseActor* actor)
{
  auto owner = il2cpp::GcHandle::Strong(_this);
  original(_this, prefab, actor);
  auto& state = OfficerPreview();
  state.board = il2cpp::GcHandle::Weak(owner.Get());
  state.gesture.Cancel();
  state.resolve_pending = true;
  state.ui_retry.Reset();
}

struct OfficerNativeOrbitUnlock {
  il2cpp::GcHandle asset, rotation, radius;
  bool             rotation_enabled = false, radius_enabled = false;
  void             Restore()
  {
    for (auto [field, changed] : {std::pair{rotation.Get<FloatConstraint>(), &rotation_enabled},
                                  std::pair{radius.Get<FloatConstraint>(), &radius_enabled}}) {
      const auto current = field ? field->TryEnabled() : il2cpp::CallResult<bool>{};
      if (*changed && current && !current.value && !field->TrySetEnabled(true))
        OfficerTraceOnce(1u << 6, "native orbit constraint flag restoration failed");
      *changed = false;
    }
  }
  ~OfficerNativeOrbitUnlock()
  { Restore(); }
};

struct OfficerWheelDelta {
  float previous = 0, requested = 0;
  float radius = 0, wheel = 0;
  bool  inject = true;
};
il2cpp::CallResult<OfficerWheelDelta> OfficerPreviewWheelDelta(OrbitFrameProvider* provider, unity::Camera* camera,
                                                               float initial_radius)
{
  auto&      state = OfficerPreview();
  const auto frame = unity::Time::frameCount();
  if (frame < 0 || state.zoom_frame == frame)
    return {};
  state.zoom_frame = frame;
  const auto wheel = unity::Input::TryMouseScrollDelta();
  if (!wheel || !std::isfinite(wheel.value.y) || wheel.value.y == 0)
    return {};
  const auto reset = provider->TryResetSnapshotTarget();
  if (!reset || unity::Alive(reset.value)) {
    OfficerTraceOnce(1u << 16, "wheel input skipped during native camera reset or unavailable reset observation");
    return {};
  }
  if (!unity::Alive(camera) || !unity::Input::PointerAvailable())
    return {};
  unity::Key::Poll();
  const auto focused = unity::Application::Class::TryCall<"get_isFocused", bool()>();
  const auto dialog  = ScreenManager::TryGetTopCanvas(2, true);
  const auto pointer = unity::Input::TryMousePosition();
  if (!focused || !focused.value || !dialog || dialog.value || unity::Key::IsInputFocused() || !pointer
      || unity::Input::GetMouseButton(0) || unity::Input::GetMouseButton(1))
    return {};
  const auto viewport = camera->TryScreenToViewport(pointer.value);
  const auto top      = ui_pointer::TopObject();
  if (!viewport || !top || top.value
      || !(viewport.value.x >= 0 && viewport.value.x <= 1 && viewport.value.y >= 0 && viewport.value.y <= 1))
    return {};
  const auto radius = provider->TryRadius(), delta = provider->TryRadiusDelta();
  if (!radius || !delta || !std::isfinite(radius.value) || !std::isfinite(delta.value) || radius.value <= 0)
    return {};
  // Native input has already run. Never apply the same wheel twice if its driver supplied a radius delta.
  if (std::abs(delta.value) > .00001f)
    return {true, {delta.value, delta.value, radius.value, wheel.value.y, false}};
  const float desired =
      std::clamp(radius.value * std::exp(-std::clamp(wheel.value.y, -4.f, 4.f) * .12f),
                 initial_radius * kOfficerCameraMinRadiusScale, initial_radius * kOfficerCameraMaxRadiusScale);
  return {true, {delta.value, desired - radius.value, radius.value, wheel.value.y, true}};
}

void OfficerPreviewNativeOrbitConstraints(auto original, OrbitFrameProvider* _this, unity::Camera* primary_camera)
{
  if (!OfficerStageActive()) {
    original(_this, primary_camera);
    return;
  }
  auto       board    = il2cpp::GcHandle::Strong(OfficerPreview().board.Get());
  const auto observed = officer_showcase_binding::NativeOrbit(board.Get<OfficerShowcaseStoryboard>());
  auto       provider = il2cpp::GcHandle::Strong(observed.provider);
  if (observed.state != officer_showcase_binding::NativeOrbitState::kReady || provider.Get() != _this) {
    original(_this, primary_camera);
    return;
  }
  OfficerNativeOrbitUnlock unlock;
  unlock.asset = il2cpp::GcHandle::Strong(_this->constraint());
  if (!unity::Alive(unlock.asset.Get())) {
    original(_this, primary_camera);
    return;
  }
  const auto initial  = _this->TryInitialData();
  auto       snapshot = il2cpp::GcHandle::Strong(initial ? initial.value : nullptr);
  const auto initial_yaw =
      unity::Alive(snapshot.Get()) ? snapshot.Get<OrbitSnapshot>()->TryRotationAngle() : il2cpp::CallResult<float>{};
  const auto initial_radius =
      unity::Alive(snapshot.Get()) ? snapshot.Get<OrbitSnapshot>()->TryRadius() : il2cpp::CallResult<float>{};
  const auto yaw = _this->TryRotationAngle(), radius = _this->TryRadius();
  if (!initial_yaw || !initial_radius || !yaw || !radius || !std::isfinite(initial_yaw.value)
      || !std::isfinite(initial_radius.value) || initial_radius.value <= 0 || !std::isfinite(yaw.value)
      || !std::isfinite(radius.value)) {
    OfficerTraceOnce(1u << 5, "native officer camera baseline unavailable");
    original(_this, primary_camera);
    return;
  }
  auto& state = OfficerPreview();
  if (state.wheel_pending) {
    if (OfficerLogging() && state.wheel_provider.Get() == _this) {
      const auto reset = _this->TryResetSnapshotTarget();
      spdlog::info("[OfficerPreviewControls] wheel follow-up: expected radius={}, observed={}, native reset={}",
                   state.wheel_expected, radius.value, reset && unity::Alive(reset.value));
    }
    state.wheel_pending = false;
    state.wheel_provider.Reset();
  }
  auto* constraints              = unlock.asset.Get<OrbitConstraint>();
  unlock.rotation                = il2cpp::GcHandle::Strong(constraints->rotation());
  unlock.radius                  = il2cpp::GcHandle::Strong(constraints->radius());
  auto*      rotation_constraint = unlock.rotation.Get<FloatConstraint>();
  auto*      radius_constraint   = unlock.radius.Get<FloatConstraint>();
  const auto rotation_enabled    = rotation_constraint ? rotation_constraint->TryEnabled() : il2cpp::CallResult<bool>{};
  const auto radius_enabled      = radius_constraint ? radius_constraint->TryEnabled() : il2cpp::CallResult<bool>{};
  if (!rotation_enabled || !radius_enabled || rotation_constraint == radius_constraint) {
    OfficerTraceOnce(1u << 4, "native orbit constraints unavailable or aliased; bounds skipped");
    original(_this, primary_camera);
    return;
  }
  for (auto* other : {constraints->elevation(), constraints->roll(), constraints->targetRadius()}) {
    if (other && (other == rotation_constraint || other == radius_constraint)) {
      OfficerTraceOnce(1u << 4, "native orbit constraints alias a preserved constraint; bounds skipped");
      original(_this, primary_camera);
      return;
    }
  }
  const auto wheel_delta = OfficerPreviewWheelDelta(_this, primary_camera, initial_radius.value);
  // The asset can be shared. Only this exact call observes disabled yaw/radius flags; elevation stays native.
  unlock.rotation_enabled     = rotation_enabled.value;
  unlock.radius_enabled       = radius_enabled.value;
  const bool changed_rotation = !unlock.rotation_enabled || rotation_constraint->TrySetEnabled(false);
  const bool changed_radius   = !unlock.radius_enabled || radius_constraint->TrySetEnabled(false);
  if (!changed_rotation || !changed_radius) {
    unlock.Restore();
    original(_this, primary_camera);
    return;
  }
  const bool wheel_applied =
      wheel_delta && wheel_delta.value.inject && _this->TrySetRadiusDelta(wheel_delta.value.requested);
  original(_this, primary_camera);
  unlock.Restore();
  // A provider without a radius driver does not clear its input delta on the next frame.
  if (wheel_applied) {
    const auto current_delta = _this->TryRadiusDelta();
    if (current_delta && current_delta.value == wheel_delta.value.requested)
      (void)_this->TrySetRadiusDelta(wheel_delta.value.previous);
  }
  const auto final_yaw = _this->TryRotationAngle(), final_radius = _this->TryRadius();
  if (final_yaw && std::isfinite(final_yaw.value))
    (void)_this->TrySetRotationAngle(std::clamp(final_yaw.value, initial_yaw.value - kOfficerCameraYawLimit,
                                                initial_yaw.value + kOfficerCameraYawLimit));
  if (final_radius && std::isfinite(final_radius.value))
    (void)_this->TrySetRadius(std::clamp(final_radius.value, initial_radius.value * kOfficerCameraMinRadiusScale,
                                         initial_radius.value * kOfficerCameraMaxRadiusScale));
  if (wheel_applied)
    OfficerTraceOnce(1u << 7, "native officer wheel zoom active");
  if (OfficerLogging() && wheel_delta && state.wheel_samples < 8) {
    ++state.wheel_samples;
    const auto result = _this->TryRadius();
    spdlog::info("[OfficerPreviewControls] wheel sample: input={}, before={}, native delta={}, requested={}, "
                 "injected={}, after native={}, after clamp={}",
                 wheel_delta.value.wheel, wheel_delta.value.radius, wheel_delta.value.previous,
                 wheel_delta.value.requested, wheel_applied, final_radius ? final_radius.value : -1.f,
                 result ? result.value : -1.f);
    if (result) {
      state.wheel_provider = il2cpp::GcHandle::Weak(_this);
      state.wheel_expected = result.value;
      state.wheel_pending  = true;
    }
  }
  if (OfficerLogging() && !(state.trace_flags & (1u << 3))) {
    state.trace_flags |= 1u << 3;
    spdlog::info("[OfficerPreviewControls] bounded native officer camera active; yaw=[{},{}], radius=[{},{}]; "
                 "opening radius={}, authored radius={}; elevation unchanged",
                 initial_yaw.value - kOfficerCameraYawLimit, initial_yaw.value + kOfficerCameraYawLimit,
                 initial_radius.value * kOfficerCameraMinRadiusScale,
                 initial_radius.value * kOfficerCameraMaxRadiusScale, radius.value, initial_radius.value);
  }
}
void ResetOfficerPreview()
{
  ++OfficerBackground().epoch;
  auto& state = OfficerPreview();
  state.gesture.Cancel();
  state.view = {};
  state.board.Reset();
  state.model.Reset();
  state.transform.Reset();
  state.ui.Forget();
  state.rotation_edited = false;
  state.resolve_pending = true;
  state.ui_retry.Reset();
  state.apply_pending                      = false;
  state.trace_flags                        = 0;
  state.zoom_frame                         = -1;
  state.wheel_samples                      = 0;
  state.wheel_pending                      = false;
  state.wheel_provider.Reset();
  state.blocked_name.clear();
}
bool InstallOfficerPreview()
{
  if (!EnsureOrbitConstraints())
    return false;
  il2cpp::HookSet hooks("OfficerPreviewControls");
  IL2CPP_STAGE_AT(
      hooks,
      il2cpp::CheckedEntry(
          OfficerShowcaseStoryboard::Class::Method<void(unity::GameObject*, OfficerShowcaseActor*)>("SpawnInstance")),
      OfficerShowcaseStoryboard_SpawnInstance_Hook);
  IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(CameraController::Class::Method<void()>("UpdateProviders")),
                  CameraController_UpdateProviders_OfficerBackground_Hook);
  return hooks.Commit();
}
} // namespace
void UpdateOfficerPreviewNativeConstraints(void (*original)(OrbitFrameProvider*, unity::Camera*),
                                           OrbitFrameProvider* provider, unity::Camera* camera)
{ OfficerPreviewNativeOrbitConstraints(original, provider, camera); }

const Feature kOfficerPreviewControls{"OfficerPreviewControls",      &Config::Patches::officerpreviewhooks,
                                      InstallOfficerPreview,         OfficerPreviewFrame,
                                      InstallRequirement::kOptional, ResetOfficerPreview};
