// [graphics] ui_scale and ui_scale_menu independently size the HUD and menus. Zero uses native scaling.
// Map target cards follow the HUD; ui_scale_side_chat can override docked chat size.
// ui_scale_ship and ui_scale_ship_icon size hulls and fleet pips.
// ui_scale_ship_label overrides the HUD size for ship nameplates when positive.

#include "config.h"
#include "features/features.h"
#include "runtime_config.h"
#include "settings/basic_gameplay_settings.h"

#include "game/app.h"
#include "game/fleet.h"
#include "game/inventory.h"
#include "game/navigation.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#if _WIN32
#include <Windows.h>
#endif

namespace
{
struct CanvasUiScaleState {
  il2cpp::GcHandle owner, transform;
  unity::Vector3   native_scale{}, applied_scale{};
  unity::Vector2   native_delta{}, applied_delta{};
  float            ratio = 1.0f;
  bool             hud = false, side_chat = false;
  int32_t          depth = 0;
};
std::vector<CanvasUiScaleState> ui_scale_canvases;
float                           ui_scale_native_factor = 0.0f, ui_scale_menu_factor = 0.0f, ui_scale_hud_factor = 0.0f;
std::optional<float>            ui_scale_loaded_ship_multiplier;
bool                            ui_scale_installed = false;
bool                            ui_scale_refresh_dpi = true;

struct UiScaleDockWidth {
  il2cpp::GcHandle     frame;
  float                preferred = 0.0f, applied = 0.0f, root_width = 0.0f, drag_request = 0.0f;
  std::optional<float> shortcut_width;
  float                chat_ratio = 1.0f;
  bool                 pending = false, restore_preferred = false;
};
// Reset releases the weak owner while the runtime is available.
auto& ui_scale_dock_width = *new UiScaleDockWidth;

struct SideChatWidthLimits {
  float minimum, preferred;
};
struct SideChatFrameLimits {
  il2cpp::GcHandle    frame;
  SideChatWidthLimits authored{};
  float               units      = 1.0f;
  float               root_width = 0.0f, available_width = 0.0f;
};
auto& side_chat_frame_limits = *new SideChatFrameLimits;

struct UiScaleScrollerRefresh {
  il2cpp::GcHandle           owner;
  ui_scroller_game::Snapshot previous{};
  bool                       observed = false, sampled = false, complete = false;
};
struct CanvasUiScaleScrollerRefresh {
  il2cpp::GcHandle                      owner;
  std::vector<UiScaleScrollerRefresh>   scrollers;
  std::chrono::steady_clock::time_point deadline;
  bool                                  discovered = false;
};
std::vector<CanvasUiScaleScrollerRefresh> ui_scale_scroller_refreshes;

bool QueueCanvasUiScaleScrollerRefresh(CanvasController* canvas, bool catalog_rebuilt = false)
{
  const auto found =
      std::ranges::find_if(ui_scale_canvases, [canvas](const auto& entry) { return entry.owner.Get() == canvas; });
  if (found == ui_scale_canvases.end() || found->hud)
    return false;
  // A faction claim can leave stale pooled rows at the restored scroll position even without scale compensation.
  if (ui_scale_menu_factor == ui_scale_hud_factor && found->ratio == 1.0f
      && !(catalog_rebuilt && il2cpp::Equals(canvas->name(), "Factions_Canvas")))
    return false;
  for (auto& work : ui_scale_scroller_refreshes)
    if (work.owner.Get() == canvas) {
      // A data rebuild can replace a canvas's scroller descendants while older work is settling.
      work.scrollers.clear();
      work.discovered = false;
      work.deadline   = std::chrono::steady_clock::now() + std::chrono::seconds(5);
      return true;
    }
  auto owner = il2cpp::GcHandle::Weak(canvas);
  if (!owner)
    return false;
  ui_scale_scroller_refreshes.push_back(
      {std::move(owner), {}, std::chrono::steady_clock::now() + std::chrono::seconds(5)});
  return true;
}

bool UiScaleScrollerNear(const ui_scroller_game::Snapshot& a, const ui_scroller_game::Snapshot& b)
{
  const auto same = [](float x, float y) { return std::abs(x - y) < 0.0001f; };
  return same(a.viewport_rect.x, b.viewport_rect.x) && same(a.viewport_rect.y, b.viewport_rect.y)
         && same(a.viewport_rect.width, b.viewport_rect.width) && same(a.viewport_rect.height, b.viewport_rect.height)
         && same(a.content_position.x, b.content_position.x) && same(a.content_position.y, b.content_position.y)
         && same(a.normalized_position.x, b.normalized_position.x)
         && same(a.normalized_position.y, b.normalized_position.y) && same(a.screen_width, b.screen_width)
         && same(a.screen_height, b.screen_height);
}

void RefreshCanvasUiScaleScrollers()
{
  if (ui_scale_scroller_refreshes.empty())
    return;
  // Recycler callbacks can reopen/rebind screens. Own this batch independently of the live queue and canvas vector.
  auto pending = std::exchange(ui_scale_scroller_refreshes, {});
  for (auto& work : pending) {
    auto  owner  = il2cpp::GcHandle::Strong(work.owner.Get());
    auto* canvas = owner.Get<CanvasController>();
    if (!unity::Alive(canvas)) {
      spdlog::debug("[UiScale] recycler refresh cancelled: owner unavailable");
      continue;
    }
    if (std::chrono::steady_clock::now() >= work.deadline) {
      const auto transition = canvas->TryCall<"get_InTransition", bool>();
      spdlog::debug("[UiScale] recycler refresh deadline: canvas={} visible={} transition_known={} transition={} "
                    "discovered={} scrollers={}",
                    il2cpp::ToUtf8(canvas->name()), canvas->Visible(), transition.succeeded, transition.value,
                    work.discovered, work.scrollers.size());
      for (size_t i = 0; i < work.scrollers.size(); ++i) {
        const auto& scroller = work.scrollers[i];
        if (scroller.complete)
          continue;
        const auto& sample = scroller.previous;
        spdlog::debug(
            "[UiScale] recycler last sample {}: observed={} initialized={} ready={} regenerating={} spawning={} "
            "initializing={} idle={} cached=({}, {}) viewport=({}, {}) position=({}, {}) normal=({}, {})",
            i, scroller.observed, sample.initialized, sample.ready, sample.regenerating, sample.spawning,
            sample.initializing, sample.Idle(), sample.screen_width, sample.screen_height, sample.viewport_rect.width,
            sample.viewport_rect.height, sample.content_position.x, sample.content_position.y,
            sample.normalized_position.x, sample.normalized_position.y);
      }
      continue;
    }
    // Show can retain yesterday's Hidden state until LateUpdate; the request is the cancellation authority.
    if (!canvas->Field<"m_visible", bool>()) {
      spdlog::debug("[UiScale] recycler refresh cancelled: canvas hidden");
      continue;
    }
    const auto transition = canvas->TryCall<"get_InTransition", bool>();
    if (!transition)
      continue;
    if (!canvas->Visible() || transition.value) {
      for (auto& scroller : work.scrollers)
        scroller.sampled = false;
      ui_scale_scroller_refreshes.push_back(std::move(work));
      continue;
    }
    if (!work.discovered) {
      auto       object_owner = il2cpp::GcHandle::Strong(canvas->gameObject());
      auto*      object       = object_owner.Get<unity::GameObject>();
      auto       array_owner  = object
                                    ? il2cpp::GcHandle::Strong(
                                          object->TryComponentsInChildren(SmartScrollerBase::Class::TypeObject(), false).value)
                                    : il2cpp::GcHandle{};
      const auto array        = il2cpp::TryReferenceArray<unity::Component*>(array_owner.Get<il2cpp::ArrayObject>());
      if (!array)
        continue;
      if (array.value)
        for (auto* component : *array.value) {
          auto* scroller = component ? component->As<SmartScrollerBase>() : nullptr;
          if (!scroller || CanvasController::Of(scroller) != canvas)
            continue;
          if (auto weak = il2cpp::GcHandle::Weak(scroller))
            work.scrollers.push_back({std::move(weak)});
        }
      work.discovered = true;
      if (work.scrollers.empty())
        spdlog::debug("[UiScale] recycler refresh found no owned active scrollers");
    }
    const auto cancelled = [canvas] {
      return !unity::Alive(canvas) || !canvas->Visible()
             || std::ranges::any_of(ui_scale_scroller_refreshes,
                                    [canvas](const auto& next) { return next.owner.Get() == canvas; });
    };
    // Native restoration can put the content back without a scroll event. Notify once at the unchanged position
    // after each recycler settles. An uninitialized sibling must not hold up a ready catalog on the same canvas.
    for (auto& pending_scroller : work.scrollers) {
      if (pending_scroller.complete)
        continue;
      if (cancelled())
        break;
      auto  root     = il2cpp::GcHandle::Strong(pending_scroller.owner.Get());
      auto* scroller = root.Get<SmartScrollerBase>();
      if (!unity::Alive(scroller) || CanvasController::Of(scroller) != canvas) {
        pending_scroller.complete = true;
        continue;
      }
      const auto observed = ui_scroller_game::ReadReady(scroller);
      if (!observed) {
        pending_scroller.complete = true;
        spdlog::debug("[UiScale] recycler refresh cancelled: scroller readiness unavailable");
        continue;
      }
      const auto& sample        = observed.value;
      const bool  ready         = sample.Idle() && std::abs(sample.screen_width - sample.viewport_rect.width) <= 0.01f
                                  && std::abs(sample.screen_height - sample.viewport_rect.height) <= 0.01f;
      const bool  stable        = pending_scroller.sampled && UiScaleScrollerNear(sample, pending_scroller.previous);
      pending_scroller.previous = sample;
      pending_scroller.observed = true;
      pending_scroller.sampled  = ready;
      if (!ready || !stable)
        continue;
      if (cancelled() || CanvasController::Of(scroller) != canvas)
        break;
      const auto current = ui_scroller_game::ReadReady(scroller);
      if (!current || !current.value.Idle() || !UiScaleScrollerNear(current.value, sample)) {
        pending_scroller.sampled = false;
        continue;
      }
      if (cancelled())
        break;
      const auto notified       = ui_scroller_game::NotifyPosition(scroller, current.value.normalized_position);
      pending_scroller.complete = true;
      spdlog::debug("[UiScale] recycler refresh notified={} position=({}, {})", notified,
                    current.value.normalized_position.x, current.value.normalized_position.y);
    }
    if (!cancelled() && std::ranges::any_of(work.scrollers, [](const auto& scroller) { return !scroller.complete; }))
      ui_scale_scroller_refreshes.push_back(std::move(work));
  }
}

bool UiScaleNear(float a, float b)
{ return std::abs(a - b) < 0.0001f; }
bool UiScaleNear(unity::Vector2 a, unity::Vector2 b)
{ return UiScaleNear(a.x, b.x) && UiScaleNear(a.y, b.y); }
bool UiScaleNear(unity::Vector3 a, unity::Vector3 b)
{ return UiScaleNear(a.x, b.x) && UiScaleNear(a.y, b.y) && UiScaleNear(a.z, b.z); }

float UiScaleRenderFactor(float setting, float native, float dpi)
{
  if (setting == 0.0f)
    return native;
  const auto factor = setting * dpi;
  return std::isnan(factor) ? 1.0f : std::clamp(factor, 0.1f, 5.0f);
}

float SideChatScaleFactor()
{
  if (ui_scale_native_factor <= 0.0f)
    return ui_scale_hud_factor;
  return UiScaleRenderFactor(Config::Get().graphics.ui_scale_side_chat, ui_scale_hud_factor, ui_scale_native_factor);
}

struct UiScaleDockLayout {
  il2cpp::GcHandle frame, rect;
  float            width, root_width, drag_request;
  bool             visible, dragging;
};

bool ValidUiScaleWidth(float width)
{ return std::isfinite(width) && width > 0.0f; }

std::optional<SideChatWidthLimits> AuthoredSideChatWidths(UIFrameComponent* frame)
{
  if (side_chat_frame_limits.frame && side_chat_frame_limits.frame.Get() == frame)
    return side_chat_frame_limits.authored;
  const auto minimum = frame->MinWidth(), preferred = frame->PreferredWidth();
  if (!ValidUiScaleWidth(minimum) || !ValidUiScaleWidth(preferred) || preferred < minimum)
    return {};
  return SideChatWidthLimits{minimum, preferred};
}

bool RestoreSideChatFrameLimits()
{
  auto* frame = side_chat_frame_limits.frame.Get<UIFrameComponent>();
  if (unity::Alive(frame))
    frame->SetWidthLimits(side_chat_frame_limits.authored.minimum, side_chat_frame_limits.authored.preferred);
  side_chat_frame_limits = {};
  return frame != nullptr;
}

std::optional<float> SideChatAvailableWidth(UIFrameManager* frames, float root_width)
{
  auto*      main    = frames->mainFrame();
  const auto minimum = unity::Alive(main) ? main->MinWidth() : 0.0f;
  if (!ValidUiScaleWidth(minimum))
    return {};
  return root_width - minimum;
}

bool UpdateSideChatFrameLimits(UIFrameManager* manager, float units, float root_width)
{
  auto& state = side_chat_frame_limits;
  auto* frame = manager->sideFrame();
  if (state.frame.Get() != frame)
    RestoreSideChatFrameLimits();
  if (!unity::Alive(frame))
    return false;
  const auto authored  = AuthoredSideChatWidths(frame);
  const auto available = SideChatAvailableWidth(manager, root_width);
  if (!authored || !available)
    return false;
  auto owner = state.frame ? il2cpp::GcHandle{} : il2cpp::GcHandle::Weak(frame);
  if (!state.frame && !owner)
    return false;
  // Native Show, drag and window sanitization all clamp the same two fields in HUD units.
  // Keep the stock limits when the main frame needs the entire viewport.
  const auto minimum   = *available > 0.0f ? std::min(authored->minimum * units, *available) : authored->minimum;
  const auto preferred = *available > 0.0f ? authored->preferred * units : authored->preferred;
  if (!frame->SetWidthLimits(minimum, preferred))
    return false;
  if (owner)
    state.frame = std::move(owner);
  state.authored        = *authored;
  state.units           = units;
  state.root_width      = root_width;
  state.available_width = *available;
  return true;
}

std::optional<float> UiScaleRectWidth(unity::RectTransform* rect)
{
  if (!unity::Alive(rect))
    return {};
  const auto width = rect->rect().width;
  if (!ValidUiScaleWidth(width))
    return {};
  return width;
}

std::optional<UiScaleDockLayout> ObserveUiScaleDockLayout(UIFrameManager* frames)
{
  if (!frames)
    return {};
  auto  frame   = il2cpp::GcHandle::Strong(frames->sideFrame());
  auto* side    = frame.Get<UIFrameComponent>();
  auto* resizer = frames->sideFrameResizer();
  if (!unity::Alive(side) || !unity::Alive(resizer))
    return {};
  auto       rect       = il2cpp::GcHandle::Strong(side->rectTransform());
  auto*      object     = side->gameObject();
  const auto visible    = object ? object->TryActiveInHierarchy() : il2cpp::CallResult<bool>{};
  const auto width      = UiScaleRectWidth(rect.Get<unity::RectTransform>());
  const auto root_width = UiScaleRectWidth(frames->canvasRoot());
  const auto drag       = resizer->TryDesiredSize();
  const auto dragging   = resizer->TryDragging();
  if (!rect || !visible || !width || !root_width || !drag || !std::isfinite(drag.value.x) || !dragging)
    return {};
  return UiScaleDockLayout{std::move(frame), std::move(rect), *width,        *root_width,
                           drag.value.x,     visible.value,   dragging.value};
}

void CaptureUiScaleDockWidth(const UiScaleDockLayout& layout, bool custom)
{
  auto& state = ui_scale_dock_width;
  if (state.frame.Get() != layout.frame.Get()) {
    const auto startup_width = state.frame ? 0.0f : state.preferred;
    state       = {};
    state.frame = il2cpp::GcHandle::Weak(layout.frame.Get());
    if (!state.frame)
      return;
    state.preferred = layout.width;
    if (custom && startup_width > 0.0f)
      if (const auto authored = AuthoredSideChatWidths(layout.frame.Get<UIFrameComponent>()))
        state.preferred = std::clamp(startup_width, authored->minimum, authored->preferred);
  } else if (state.drag_request != layout.drag_request
             || (!state.pending && UiScaleNear(state.root_width, layout.root_width)
                 && !UiScaleNear(state.applied, layout.width))) {
    // A native drag or an explicit resize on the same layout supplies a new width. A viewport clamp does not.
    state.preferred = layout.width / state.chat_ratio;
    state.shortcut_width.reset();
  }
  state.drag_request = layout.drag_request;
  state.pending      = true;
}

void ApplyUiScaleDockWidth(UIFrameManager* frames, const UiScaleDockLayout& layout,
                           const std::optional<UiScaleDockLayout>& before, float chat_ratio, bool restore_width,
                           bool bounds_changed)
{
  auto& state = ui_scale_dock_width;
  if (state.frame.Get() != layout.frame.Get()) {
    state = {};
    return;
  }
  const bool chat_changed = restore_width || bounds_changed || !UiScaleNear(state.chat_ratio, chat_ratio);
  // Resizing a hidden side frame moves the main frame. A drag owns both anchors until it finishes.
  if (!layout.visible || layout.dragging
      || (side_chat_frame_limits.frame && side_chat_frame_limits.available_width <= 0.0f)
      || (!chat_changed && before && UiScaleNear(before->root_width, layout.root_width)))
    return;
  if (restore_width)
    if (const auto available = SideChatAvailableWidth(frames, layout.root_width); available && *available <= 0.0f)
      return;
  if (state.drag_request != layout.drag_request) {
    state.preferred = layout.width / chat_ratio;
    state.shortcut_width.reset();
  } else {
    const auto base_width    = restore_width ? state.preferred : state.shortcut_width.value_or(state.preferred);
    auto       desired_width = base_width * chat_ratio;
    if (chat_ratio != 1.0f)
      if (const auto authored = AuthoredSideChatWidths(layout.frame.Get<UIFrameComponent>()))
        desired_width = std::max(desired_width, authored->minimum * chat_ratio);
    // A smaller chat scale must not widen a dock the player has narrowed below the requested size.
    if (!restore_width && chat_ratio < state.chat_ratio && before && UiScaleNear(before->root_width, layout.root_width))
      desired_width = std::min(desired_width, layout.width);
    if ((bounds_changed || !UiScaleNear(desired_width, layout.width)) && !frames->ResizeSideFrame(desired_width))
      return;
  }
  const auto applied = UiScaleRectWidth(layout.rect.Get<unity::RectTransform>());
  if (!applied || state.frame.Get() != layout.frame.Get())
    return;
  if (restore_width)
    state.shortcut_width.reset();
  state.restore_preferred = false;
  state.applied      = *applied;
  state.root_width   = layout.root_width;
  state.drag_request = layout.drag_request;
  state.chat_ratio   = chat_ratio;
  state.pending      = false;
}

// Increasing the logical viewport as its content shrinks preserves the native edge anchors and click geometry.
unity::Vector2 UiScaleViewportDelta(unity::Vector2 native_delta, unity::Vector2 parent_size, unity::Vector2 anchor_min,
                                    unity::Vector2 anchor_max, float ratio)
{
  const auto inverse = 1.0f / ratio - 1.0f;
  return {native_delta.x + ((anchor_max.x - anchor_min.x) * parent_size.x + native_delta.x) * inverse,
          native_delta.y + ((anchor_max.y - anchor_min.y) * parent_size.y + native_delta.y) * inverse};
}

bool IsDockedChatParent(unity::Transform* parent)
{
  auto* object = parent ? parent->gameObject() : nullptr;
  return object && object->NameIs("SideFrame");
}

float FitSideChatRatio(float width, float ratio, SideChatWidthLimits authored)
{
  // The chat draws into width / ratio Unity units, regardless of the HUD's frame bounds.
  return std::clamp(ratio, width / authored.preferred, width / authored.minimum);
}

struct SideChatFit {
  float width, ratio;
  gameplay_settings::ScaleLimits limits;
  bool                           fitted;
};

std::optional<SideChatFit> CurrentSideChatFit()
{
  auto* screen = ScreenManager::Existing();
  auto* frames = unity::Alive(screen) ? screen->frameManager() : nullptr;
  auto* frame  = frames ? frames->sideFrame() : nullptr;
  if (!unity::Alive(frame))
    return {};
  auto* object = frame->gameObject();
  if (!object || !object->activeInHierarchy())
    return {};
  auto*      rect  = frame->rectTransform();
  const auto width = UiScaleRectWidth(rect);
  const auto authored = AuthoredSideChatWidths(frame);
  if (!width || !authored)
    return {};
  const auto                     units     = ui_scale_hud_factor / ui_scale_native_factor;
  const auto                     ratio     = SideChatScaleFactor() / ui_scale_hud_factor;
  const auto                     custom    = Config::Get().graphics.ui_scale_side_chat > 0.0f;
  const auto                     fitted    = custom ? FitSideChatRatio(*width, ratio, *authored) : ratio;
  float                          narrowest = authored->minimum / units;
  float                          widest    = 0.0f;
  if (custom) {
    narrowest = frame->MinWidth();
    widest = frames->MaxSideFrameWidth();
  } else {
    // The first shortcut will switch the frame to custom width limits.
    const auto root_width = UiScaleRectWidth(frames->canvasRoot());
    if (root_width)
      if (const auto available = SideChatAvailableWidth(frames, *root_width)) {
        widest = std::min(*available, authored->preferred / units);
        narrowest = std::min(narrowest, *available);
      }
  }
  gameplay_settings::ScaleLimits limits;
  if (ValidUiScaleWidth(narrowest))
    limits.minimum = narrowest / authored->preferred * units;
  if (ValidUiScaleWidth(widest))
    limits.maximum = widest / authored->minimum * units;
  return SideChatFit{*width, fitted, limits, !UiScaleNear(fitted, ratio)};
}

bool IsHudScaleCanvas(CanvasController* canvas, unity::RectTransform* rect, std::string_view name)
{
  // The navigation owner and its target-card template belong to the HUD even with no bound context.
  if (name.starts_with("HUD") || name.starts_with("Hud") || name == "NavigationInteractionUI"
      || name == "ObjectViewerTemplate_Canvas")
    return true;
  auto* context = canvas->Context();
  if (context
      && (il2cpp::ClassName(context->klass).starts_with("Digit.Prime.HUD.")
          || context->Is<NavigationInteractionUIContext>()))
    return true;
  // The same chat screen is used fullscreen and docked. Only its native side-frame placement is part of the HUD.
  return name == "MainChatScreen_Canvas" && IsDockedChatParent(rect->parent());
}

// Known absence is ID zero; unavailable observations stay distinct from a hidden or passive canvas.
il2cpp::CallResult<int32_t> UiScaleDialogId(int32_t priority)
{
  const auto top = ScreenManager::TryGetTopCanvas(priority, true);
  if (!top)
    return {};
  if (!top.value)
    return {true, 0};
  auto       owner  = il2cpp::GcHandle::Strong(top.value);
  auto*      canvas = owner.Get<CanvasController>();
  const auto alive  = unity::TryAlive(canvas);
  if (!alive)
    return {};
  if (!alive.value)
    return {true, 0};
  const auto visible = canvas->TryCall<"get_Visible", bool>();
  if (!visible)
    return {};
  if (!visible.value)
    return {true, 0};
  const auto exclusive = canvas->TryExclusiveInput();
  if (!exclusive)
    return {};
  // A notification can share the dialog layer without taking input from the underlying activity.
  if (!exclusive.value)
    return {true, 0};
  const auto active = unity::TryActiveAndEnabled(canvas);
  if (!active)
    return {};
  if (!active.value)
    return {true, 0};
  const auto transitioning = canvas->TryCall<"get_InTransition", bool>();
  if (!transitioning || transitioning.value)
    return {};
  const auto id = unity::TryInstanceId(canvas);
  if (!id || id.value == 0)
    return {};
  return id;
}

void SaveUiScaleValue(const gameplay_settings::Key& key, double value)
{ runtime_config::SaveSetting(key.section, key.name, value, key.delay); }

void ApplyCanvasUiScale(CanvasUiScaleState& state, CanvasController* opening = nullptr,
                        CanvasController* overlay = nullptr)
{
  auto* canvas = state.owner.Get<CanvasController>();
  if (!unity::Alive(canvas) || (canvas != opening && canvas != overlay && !canvas->Visible()))
    return;
  auto* rect = state.transform.Get<unity::RectTransform>();
  if (!unity::Alive(rect))
    return;

  auto* parent      = rect->parent();
  auto* parent_rect = parent ? parent->As<unity::RectTransform>() : nullptr;
  if (!parent_rect || ui_scale_hud_factor <= 0.0f || ui_scale_menu_factor <= 0.0f)
    return;
  float inherited = 1.0f;
  for (auto* ancestor = parent; ancestor; ancestor = ancestor->parent())
    for (const auto& other : ui_scale_canvases)
      if (&other != &state && other.ratio != 1.0f && other.transform.Get() == ancestor)
        inherited *= other.ratio;
  float desired = state.hud ? ui_scale_hud_factor : ui_scale_menu_factor;
  if (state.side_chat) {
    // Chat can move between frames without Show. Keep scroller classification aligned with its placement.
    state.hud = IsDockedChatParent(parent);
    desired   = state.hud ? SideChatScaleFactor() : ui_scale_menu_factor;
  }
  auto       ratio       = desired / ui_scale_hud_factor / inherited;
  const bool compensated = state.ratio != 1.0f;
  const bool fit_chat    = state.side_chat && state.hud && Config::Get().graphics.ui_scale_side_chat > 0.0f;
  if (!std::isfinite(ratio) || ratio <= 0.0f || (ratio == 1.0f && !compensated && !fit_chat))
    return;
  const auto bounds = parent_rect->TryCall<"get_rect", unity::Rect>();
  if (!bounds || !std::isfinite(bounds.value.width) || bounds.value.width <= 0 || bounds.value.height <= 0)
    return;
  if (fit_chat) {
    auto* frame = ui_scale_dock_width.frame.Get<UIFrameComponent>();
    const auto authored =
        unity::Alive(frame) && frame->rectTransform() == parent_rect ? AuthoredSideChatWidths(frame) : std::nullopt;
    ratio = authored ? FitSideChatRatio(bounds.value.width, ratio, *authored) : 1.0f;
  }
  if (ratio == 1.0f && !compensated)
    return;
  const auto scale  = rect->TryCall<"get_localScale", unity::Vector3>();
  const auto delta  = rect->TryCall<"get_sizeDelta", unity::Vector2>();
  const auto min    = rect->TryCall<"get_anchorMin", unity::Vector2>();
  const auto max    = rect->TryCall<"get_anchorMax", unity::Vector2>();
  if (!scale || !delta || !min || !max)
    return;

  // Native layout/animation may update only one axis. Keep untouched axes on their unmodified baseline.
  const auto baseline = [compensated](float current, float applied, float native) {
    return compensated && UiScaleNear(current, applied) ? native : current;
  };
  const unity::Vector3 native_scale{baseline(scale.value.x, state.applied_scale.x, state.native_scale.x),
                                    baseline(scale.value.y, state.applied_scale.y, state.native_scale.y),
                                    baseline(scale.value.z, state.applied_scale.z, state.native_scale.z)};
  const unity::Vector2 native_delta{baseline(delta.value.x, state.applied_delta.x, state.native_delta.x),
                                    baseline(delta.value.y, state.applied_delta.y, state.native_delta.y)};
  const auto           next_scale = native_scale * ratio;
  const auto           next_delta =
      UiScaleViewportDelta(native_delta, {bounds.value.width, bounds.value.height}, min.value, max.value, ratio);
  if (!std::isfinite(next_scale.x) || !std::isfinite(next_scale.y) || !std::isfinite(next_scale.z)
      || !std::isfinite(next_delta.x) || !std::isfinite(next_delta.y))
    return;
  const bool write_scale = !UiScaleNear(scale.value, next_scale);
  const bool write_delta = !UiScaleNear(delta.value, next_delta);
  if (write_scale || write_delta)
    QueueCanvasUiScaleScrollerRefresh(canvas);
  state.native_delta  = native_delta;
  state.applied_delta = next_delta;
  state.native_scale  = native_scale;
  state.applied_scale = next_scale;
  state.ratio         = ratio;
  if (write_scale)
    rect->SetLocalScale(next_scale);
  if (write_delta)
    rect->Set<"sizeDelta">(next_delta);
}

void RetireUiScaleCanvases()
{
  std::erase_if(ui_scale_canvases, [](const CanvasUiScaleState& state) {
    return !unity::Alive(state.owner.Get<CanvasController>()) || !unity::Alive(state.transform.Get<unity::Transform>());
  });
}

void TrackCanvasUiScale(CanvasController* canvas, bool navigation_overlay = false)
{
  const auto find_owner = [canvas] {
    return std::ranges::find_if(ui_scale_canvases,
                                [canvas](const CanvasUiScaleState& state) { return state.owner.Get() == canvas; });
  };
  auto* transform = canvas->transform();
  auto* rect      = transform ? transform->As<unity::RectTransform>() : nullptr;
  if (!rect) {
    if (const auto found = find_owner(); found != ui_scale_canvases.end())
      ui_scale_canvases.erase(found);
    return;
  }
  const auto name  = il2cpp::ToUtf8(canvas->name());
  const bool hud   = navigation_overlay || IsHudScaleCanvas(canvas, rect, name);
  int32_t    depth = 0;
  for (auto* parent = rect->parent(); parent; parent = parent->parent())
    ++depth;
  const auto found = find_owner();
  if (found != ui_scale_canvases.end() && found->transform.Get() == transform) {
    found->hud = hud;
    if (found->depth == depth)
      return;
    found->depth = depth;
  } else {
    CanvasUiScaleState state;
    state.owner     = il2cpp::GcHandle::Weak(canvas);
    state.transform = il2cpp::GcHandle::Weak(transform);
    state.hud       = hud;
    state.side_chat = name == "MainChatScreen_Canvas";
    state.depth     = depth;
    if (!state.owner || !state.transform)
      return;
    if (found != ui_scale_canvases.end())
      *found = std::move(state);
    else
      ui_scale_canvases.push_back(std::move(state));
  }
  std::ranges::stable_sort(ui_scale_canvases, {}, &CanvasUiScaleState::depth);
}

CanvasController* NavigationEntityScaleCanvas()
{
  auto* section    = NavigationSectionManager::Instance();
  auto* navigation = section ? section->NavigationManager() : nullptr;
  auto* overlay    = navigation ? navigation->EntityUICanvas() : nullptr;
  return unity::Alive(overlay) ? overlay->Controller() : nullptr;
}

void RefreshCanvasUiScales(CanvasController* opening = nullptr)
{
  const bool menu_split  = !UiScaleNear(ui_scale_hud_factor, ui_scale_menu_factor);
  const bool custom_chat = Config::Get().graphics.ui_scale_side_chat > 0.0f;
  const auto needs_scale = [menu_split, custom_chat](const CanvasUiScaleState& state) {
    return menu_split || (custom_chat && state.side_chat) || state.ratio != 1.0f;
  };
  if (!menu_split && std::ranges::none_of(ui_scale_canvases, needs_scale))
    return;

  // Navigation can display name and level plates while its controller still reports hidden.
  CanvasController* overlay = nullptr;
  if (menu_split || std::ranges::any_of(ui_scale_canvases, [](const auto& state) {
        return !state.side_chat && state.ratio != 1.0f;
      })) {
    if (auto* owner = NavigationEntityScaleCanvas(); unity::Alive(owner)) {
      overlay = owner;
      TrackCanvasUiScale(overlay, true);
    }
  }
  RetireUiScaleCanvases();
  for (auto& state : ui_scale_canvases)
    if (needs_scale(state))
      ApplyCanvasUiScale(state, opening, overlay);
}

void ObserveCanvasUiScale(CanvasController* canvas)
{
  RetireUiScaleCanvases();
  TrackCanvasUiScale(canvas);
  RefreshCanvasUiScales(canvas);
}

void ResetUiScaleState()
{
  ui_scale_canvases.clear();
  ui_scale_scroller_refreshes.clear();
  ui_scale_loaded_ship_multiplier.reset();
  RestoreSideChatFrameLimits();
  ui_scale_dock_width = {};
  ui_scale_native_factor = ui_scale_menu_factor = ui_scale_hud_factor = 0.0f;
  ui_scale_refresh_dpi = true;
}

// Ships already in the system keep the scale they were loaded with, so rescale them by the change.
void RescaleLoadedShips(float old_multiplier, float new_multiplier)
{
  if (!std::isfinite(old_multiplier) || !std::isfinite(new_multiplier) || old_multiplier <= 0.0f
      || new_multiplier <= 0.0f)
    return;

  const auto ratio = new_multiplier / old_multiplier;
  if (!std::isfinite(ratio) || ratio <= 0.0f || ratio == 1.0f)
    return;
  for (auto* selector : unity::Instances<FleetMeshSelector>()) {
    auto* object    = selector->LoadedObject();
    auto* transform = object ? object->transform() : nullptr;
    if (!transform)
      continue;
    const auto local_scale = transform->TryCall<"get_localScale", unity::Vector3>();
    if (local_scale) {
      const auto next = local_scale.value * ratio;
      if (std::isfinite(next.x) && std::isfinite(next.y) && std::isfinite(next.z))
        transform->SetLocalScale(next);
    }
  }
}

float UiScaleShipMultiplier(float setting)
{ return std::isfinite(setting) && setting > 0.0f ? setting : 1.0f; }

struct UiTransformScale {
  unity::Vector3   native{}, applied{};
  float            multiplier = 1.0f;
};

// Pooled transforms can acquire new authored values one axis at a time between mod writes.
bool WriteUiTransformScale(unity::Transform* transform, UiTransformScale& state, float multiplier)
{
  auto  transform_root = il2cpp::GcHandle::Strong(transform);
  if (!transform_root)
    return false;
  const auto current = transform->TryLocalScale();
  if (!current)
    return false;
  const auto  baseline = [](float value, float applied, float native) { return value == applied ? native : value; };
  const auto& value    = current.value;
  const unity::Vector3 native{baseline(value.x, state.applied.x, state.native.x),
                              baseline(value.y, state.applied.y, state.native.y),
                              baseline(value.z, state.applied.z, state.native.z)};
  const auto           next = native * multiplier;
  if (!std::isfinite(next.x) || !std::isfinite(next.y) || !std::isfinite(next.z))
    return false;
  if ((value.x != next.x || value.y != next.y || value.z != next.z) && !transform->TrySetLocalScale(next))
    return false;
  state.native     = native;
  state.applied    = next;
  state.multiplier = multiplier;
  return true;
}

// --- System View ship labels ---

struct ShipLabelScaleTarget {
  il2cpp::GcHandle transform;
  UiTransformScale scale;
  bool             recheck_scale = false;
  bool             deferred      = false;
};
struct ShipLabelScaleBinding {
  il2cpp::GcHandle     widget;
  ShipLabelScaleTarget target;
};
auto& ship_label_scales          = *new std::unordered_map<NavigationFleetWidget*, ShipLabelScaleBinding>;
auto& ship_label_restores        = *new std::vector<ShipLabelScaleTarget>;
float ship_label_last_multiplier = 1.0f;
bool  ship_label_scale_installed = false;

il2cpp::CallResult<unity::Transform*> ObserveShipNameplate(NavigationFleetWidget* widget)
{
  const auto observe_transform = [](auto* object) -> il2cpp::CallResult<unity::Transform*> {
    const auto alive = unity::TryAlive(object);
    if (!alive)
      return {};
    return alive.value ? object->template TryCall<"get_transform", unity::Transform*>()
                       : il2cpp::CallResult<unity::Transform*>{true, nullptr};
  };
  const auto root  = observe_transform(widget->widgetInnerParentObject());
  const auto name  = observe_transform(widget->fleetNameUIText());
  const auto level = observe_transform(widget->fleetLevelUIText());
  if (!root || !name || !level)
    return {};
  if (!root.value || !name.value || !level.value)
    return {true, nullptr};
  const auto plate        = name.value->TryCall<"get_parent", unity::Transform*>();
  const auto level_parent = level.value->TryCall<"get_parent", unity::Transform*>();
  if (!plate || !level_parent)
    return {};
  if (!plate.value || plate.value == root.value || plate.value != level_parent.value)
    return {true, nullptr};
  const auto alive = unity::TryAlive(plate.value);
  if (!alive)
    return {};
  if (!alive.value)
    return {true, nullptr};

  // The name and level share the background transform inside the fleet presentation. The outer group also
  // contains mission and event markers, so scale only the verified plate subtree.
  for (auto* child = plate.value; child;) {
    const auto parent = child->TryCall<"get_parent", unity::Transform*>();
    if (!parent)
      return {};
    if (parent.value == root.value)
      return plate;
    child = parent.value;
  }
  return {true, nullptr};
}

float ShipLabelMultiplier()
{
  const auto setting = Config::Get().graphics.ui_scale_ship_label;
  if (!std::isfinite(setting) || setting <= 0.0f || ui_scale_hud_factor <= 0.0f)
    return 1.0f; // The authored nameplate inherits the HUD scale.
  // Custom size is relative to the native HUD factor.
  return UiScaleShipMultiplier(setting * (ui_scale_native_factor / ui_scale_hud_factor));
}

bool ApplyShipLabelScale(ShipLabelScaleTarget& target, float multiplier)
{
  if (!target.recheck_scale && target.scale.multiplier == multiplier)
    return true;
  auto*      transform = target.transform.Get<unity::Transform>();
  const auto alive     = unity::TryAlive(transform);
  if (!alive)
    return false;
  if (!alive.value)
    return true;
  if (!WriteUiTransformScale(transform, target.scale, multiplier))
    return false;
  target.recheck_scale = false;
  return true;
}

void RetireShipLabel(ShipLabelScaleTarget& target)
{
  if (target.transform && !ApplyShipLabelScale(target, 1.0f))
    ship_label_restores.emplace_back(std::move(target));
}

bool RefreshShipLabelBinding(NavigationFleetWidget* widget, ShipLabelScaleTarget& target, float multiplier)
{
  if (!target.transform) {
    // A pooled plate may need an earlier custom scale undone even at native size.
    const bool can_defer = multiplier == 1.0f && ship_label_restores.empty();
    if (can_defer && target.deferred)
      return true;

    const auto context = widget->TryCall<"get_Context", FleetDeployedData*>();
    if (!context)
      return true; // Retry an unavailable observation, but drop a confirmed empty pool slot.
    if (!context.value)
      return false;

    // Keep only the widget until a scale change. Context rebinds release this target.
    target.deferred = can_defer;
    if (can_defer)
      return true;

    const auto plate = ObserveShipNameplate(widget);
    if (!plate)
      return true; // Keep the live binding so discovery can retry.
    if (!plate.value)
      return false;
    const auto pending = std::ranges::find_if(
        ship_label_restores, [&](const auto& retired) { return retired.transform.Get() == plate.value; });
    if (pending != ship_label_restores.end()) {
      target = std::move(*pending);
      ship_label_restores.erase(pending);
      // The game may reauthor the pooled scale even when the requested multiplier stayed the same.
      target.recheck_scale = true;
    } else {
      target.transform = il2cpp::GcHandle::Weak(plate.value);
      if (!target.transform)
        return true;
    }
  }
  ApplyShipLabelScale(target, multiplier);
  return true;
}

void ShipLabelScaleFrame()
{
  if (ship_label_scales.empty() && ship_label_restores.empty())
    return;
  const auto multiplier = ShipLabelMultiplier();
  static auto next_sweep = std::chrono::steady_clock::time_point{};
  const auto  now        = std::chrono::steady_clock::now();
  if (std::exchange(ship_label_last_multiplier, multiplier) == multiplier && now < next_sweep)
    return;
  next_sweep = now + std::chrono::seconds(10);
  for (auto it = ship_label_scales.begin(); it != ship_label_scales.end();) {
    auto&      binding = it->second;
    auto*      widget  = binding.widget.Get<NavigationFleetWidget>();
    const auto alive   = unity::TryAlive(widget);
    if (alive && (!alive.value || !RefreshShipLabelBinding(widget, binding.target, multiplier))) {
      RetireShipLabel(binding.target);
      it = ship_label_scales.erase(it);
      continue;
    }
    ++it;
  }
  for (auto it = ship_label_restores.begin(); it != ship_label_restores.end();) {
    if (ApplyShipLabelScale(*it, 1.0f))
      it = ship_label_restores.erase(it);
    else
      ++it;
  }
}

void ResetShipLabelScales()
{
  ship_label_scales.clear();
  ship_label_restores.clear();
  ship_label_last_multiplier = 1.0f;
}

// --- System View ship icons ---

struct ShipIconScaleState {
  il2cpp::GcHandle object;
  UiTransformScale scale;
};
std::unordered_map<unity::GameObject*, ShipIconScaleState> ship_icon_scales;
float                                                      ship_icon_last_setting = 1.0f;

void WriteShipIconScale(unity::GameObject* object, ShipIconScaleState& state, float multiplier)
{
  auto object_root = il2cpp::GcHandle::Strong(object);
  if (object_root)
    WriteUiTransformScale(object->transform(), state.scale, multiplier);
}

void ScaleSelectedShipIcon(FleetMeshSelector* selector, float multiplier)
{
  auto* pip    = selector->activeMeshObject();
  auto* object = pip ? pip->object() : nullptr;
  if (multiplier == 1.0f && !ship_icon_scales.contains(object))
    return;
  const auto alive = unity::TryAlive(object);
  if (!alive || !alive.value)
    return;
  auto& state = ship_icon_scales[object];
  // A collected wrapper's address can be reused by a new pip.
  if (state.object.Get() != object)
    state = {il2cpp::GcHandle::Weak(object)};
  if (state.object)
    WriteShipIconScale(object, state, multiplier);
  if (!state.object || (multiplier == 1.0f && state.scale.multiplier == 1.0f))
    ship_icon_scales.erase(object);
}

bool ScaleTrackedShipIcons(float multiplier)
{
  if (!FleetMeshSelectorTrackingAvailable())
    return false;
  for (auto* selector : unity::Instances<FleetMeshSelector>()) {
    const auto alive = unity::TryAlive(selector);
    if (!alive)
      return false;
    if (!alive.value)
      continue;
    // Match FindObjectsOfType's active hierarchy filter, including disabled components on active objects.
    auto*      owner  = selector->Call<"get_gameObject", unity::GameObject*>();
    const auto active = owner ? owner->TryActiveInHierarchy() : il2cpp::CallResult<bool>{};
    if (!active)
      return false;
    if (active.value)
      ScaleSelectedShipIcon(selector, multiplier);
  }
  return true;
}

void ShipIconScaleFrame()
{
  const float multiplier = UiScaleShipMultiplier(Config::Get().graphics.ui_scale_ship_icon);
  const float previous   = std::exchange(ship_icon_last_setting, multiplier);
  static auto next_sweep = std::chrono::steady_clock::time_point{};
  if (previous == multiplier && (ship_icon_scales.empty() || std::chrono::steady_clock::now() < next_sweep))
    return;
  next_sweep = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  for (auto it = ship_icon_scales.begin(); it != ship_icon_scales.end();) {
    auto*      object = it->second.object.Get<unity::GameObject>();
    const auto alive  = unity::TryAlive(object);
    if (alive && alive.value && it->second.scale.multiplier != multiplier)
      WriteShipIconScale(object, it->second, multiplier);
    if ((alive && !alive.value) || (multiplier == 1.0f && it->second.scale.multiplier == 1.0f))
      it = ship_icon_scales.erase(it);
    else
      ++it;
  }
  // Existing pips need discovery only when first enabling scaling. Subsequent selections arrive through the hook.
  if (previous == 1.0f && multiplier != 1.0f && !ScaleTrackedShipIcons(multiplier))
    for (auto* selector : il2cpp::Items(unity::FindObjectsOfType<FleetMeshSelector>()))
      if (selector)
        ScaleSelectedShipIcon(selector, multiplier);
}

void FleetMeshSelector_SetActiveFleetMesh_Hook(auto original, FleetMeshSelector* _this, FleetDeployedData* data,
                                               unity::Material* far_material, unity::Material* faction,
                                               unity::Material* rarity, bool selected, int32_t strength)
{
  original(_this, data, far_material, faction, rarity, selected, strength);
  const float multiplier = UiScaleShipMultiplier(Config::Get().graphics.ui_scale_ship_icon);
  if (multiplier != 1.0f || !ship_icon_scales.empty())
    ScaleSelectedShipIcon(_this, multiplier);
}

// --- System View ship models ---

void UiScaleShipFrame()
{
  const auto next     = UiScaleShipMultiplier(Config::Get().graphics.ui_scale_ship);
  const auto previous = std::exchange(ui_scale_loaded_ship_multiplier, next);
  if (previous && *previous != next)
    RescaleLoadedShips(*previous, next);
}

// The scale a ship model is loaded with; ships loaded earlier are handled by RescaleLoadedShips.
bool SystemViewShip_TryGetShipAssetBundleResource_Hook(auto original, il2cpp::Object* _this, float* scale,
                                                       void** asset_bundle_resource)
{
  const auto result = original(_this, scale, asset_bundle_resource);
  if (result && scale) {
    // If the loader runs before our frame callback after a settings change, reconcile the loaded models first.
    UiScaleShipFrame();
    const auto next = *scale * ui_scale_loaded_ship_multiplier.value_or(1.0f);
    if (std::isfinite(next))
      *scale = next;
  }
  return result;
}

unity::Canvas* AttachedCanvas(unity::Component* component)
{
  auto* object = component->gameObject();
  auto* canvas = unity::Alive(object) ? object->GetComponent<unity::Canvas>() : nullptr;
  return unity::Alive(canvas) ? canvas : nullptr;
}

float ApplyHudScale(unity::CanvasScaler* scaler, float hud, float native)
{
  scaler->SetScaleFactor(hud);
  auto* canvas = scaler->canvas();
  if (unity::Alive(canvas)) {
    static bool reported = false;
    if (!scaler->TryApplyScaleFactor(hud) && !std::exchange(reported, true))
      spdlog::warn("[UiScale] Immediate HUD scaling failed on a live canvas (requested {}, game scale {})", hud,
                   native);
  } else {
    // OnEnable sets the scaler's cached canvas. The attached component can report Unity's current scale meanwhile.
    static bool reported = false;
    if (!std::exchange(reported, true))
      spdlog::info("[UiScale] Waiting for the HUD canvas to apply scale {}", hud);
    canvas = AttachedCanvas(scaler);
  }
  // Native SetScaleFactor can return early when the requested factor matches its last value.
  return unity::Alive(canvas) ? canvas->scaleFactor() : 0.0f;
}

template <typename T> std::string UiScaleTraceValue(il2cpp::CallResult<T> value)
{
  if (!value)
    return "?";
  if constexpr (std::is_same_v<T, unity::Vector3>)
    return fmt::format("{:.3f}", value.value.x);
  else if constexpr (std::is_same_v<T, float>)
    return fmt::format("{:.3f}", value.value);
  else if constexpr (std::is_enum_v<T>)
    return fmt::format("{}", static_cast<std::underlying_type_t<T>>(value.value));
  else
    return fmt::format("{}", value.value);
}

void TraceNavigationUiScale()
{
  static std::chrono::steady_clock::time_point next_sample;
  static std::string                           previous;
  const auto&                                  graphics = Config::Get().graphics;
  if (!graphics.ui_scale_logging) {
    previous.clear();
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  if (now < next_sample)
    return;
  next_sample = now + std::chrono::milliseconds(250);

  auto*      sections = Hub::Sections();
  const auto scene = sections ? sections->TryCall<"get_CurrentSection", SectionID>() : il2cpp::CallResult<SectionID>{};
  auto*      manager = ScreenManager::Existing();
  auto*      scaler  = unity::Alive(manager) ? manager->canvasRootScaler() : nullptr;
  if (!unity::Alive(scaler))
    scaler = nullptr;
  auto*      cached      = scaler ? scaler->canvas() : nullptr;
  const auto cache_alive = scaler ? unity::TryAlive(cached) : il2cpp::CallResult<bool>{};
  auto*      root        = cache_alive && cache_alive.value ? cached : (scaler ? AttachedCanvas(scaler) : nullptr);
  auto*      overlay     = NavigationEntityScaleCanvas();
  auto*      canvas      = unity::Alive(overlay) ? overlay : nullptr;
  auto*      overlay_ui  = canvas ? AttachedCanvas(canvas) : nullptr;
  auto*      rect        = canvas ? canvas->transform() : nullptr;
  auto*      parent      = unity::Alive(rect) ? rect->parent() : nullptr;
  const auto local_scale = [](unity::Transform* transform) {
    return unity::Alive(transform) ? transform->TryCall<"get_localScale", unity::Vector3>()
                                   : il2cpp::CallResult<unity::Vector3>{};
  };
  const auto world_scale = [](unity::Transform* transform) {
    return unity::Alive(transform) ? transform->TryCall<"get_lossyScale", unity::Vector3>()
                                   : il2cpp::CallResult<unity::Vector3>{};
  };
  const auto canvas_factor = [](unity::Canvas* value) {
    return value ? value->TryCall<"get_scaleFactor", float>() : il2cpp::CallResult<float>{};
  };
  auto snapshot = fmt::format(
      "section={} hud_setting={:.3f} menu_setting={:.3f} native={:.3f} hud_applied={:.3f} menu_target={:.3f} "
      "root_canvas={} root_factor={} cached_canvas_live={} ship_label={:.3f} label_multiplier={:.3f} "
      "overlay={} overlay_visible={} overlay_factor={} overlay_local={} overlay_world={} parent={} parent_world={}",
      UiScaleTraceValue(scene), graphics.ui_scale, graphics.ui_scale_menu, ui_scale_native_factor, ui_scale_hud_factor,
      ui_scale_menu_factor, UiScaleTraceValue(unity::TryInstanceId(root)), UiScaleTraceValue(canvas_factor(root)),
      UiScaleTraceValue(cache_alive), graphics.ui_scale_ship_label, ShipLabelMultiplier(),
      UiScaleTraceValue(unity::TryInstanceId(canvas)),
      UiScaleTraceValue(canvas ? canvas->TryCall<"get_Visible", bool>() : il2cpp::CallResult<bool>{}),
      UiScaleTraceValue(canvas_factor(overlay_ui)), UiScaleTraceValue(local_scale(rect)),
      UiScaleTraceValue(world_scale(rect)), UiScaleTraceValue(unity::TryInstanceId(parent)),
      UiScaleTraceValue(world_scale(parent)));
  for (auto* ancestor = rect; unity::Alive(ancestor); ancestor = ancestor->parent()) {
    for (const auto& state : ui_scale_canvases) {
      if (state.transform.Get() != ancestor || (ancestor != rect && state.ratio == 1.0f))
        continue;
      auto* owner = state.owner.Get<CanvasController>();
      snapshot += fmt::format(
          " | canvas={} visible={} hud={} ratio={:.3f} local={} expected={:.3f} baseline={:.3f}",
          UiScaleTraceValue(unity::TryInstanceId(owner)),
          UiScaleTraceValue(unity::Alive(owner) ? owner->TryCall<"get_Visible", bool>() : il2cpp::CallResult<bool>{}),
          state.hud, state.ratio, UiScaleTraceValue(local_scale(ancestor)), state.applied_scale.x,
          state.native_scale.x);
    }
  }
  if (snapshot != previous) {
    spdlog::info("[UiScale] {}", snapshot);
    previous = snapshot;
  }
}

void UiScaleFrame()
{
  UiScaleShipFrame();
  TraceNavigationUiScale();
}

void UpdateHudScale(ScreenManager* screen)
{
  auto* scaler = screen->canvasRootScaler();
  if (!unity::Alive(scaler))
    return;
  const auto native = scaler->scaleFactor();
  if (!std::isfinite(native) || native <= 0.0f)
    return;
  // Native scaling can span monitor changes. Refresh the cached DPI on the first custom frame.
  const auto& graphics    = Config::Get().graphics;
  const bool  use_native  = graphics.ui_scale == 0.0f && graphics.ui_scale_menu == 0.0f;
  const auto  dpi         = use_native ? 1.0f : WindowDpiScale(ui_scale_refresh_dpi);
  ui_scale_refresh_dpi = use_native;
  const auto  hud         = UiScaleRenderFactor(graphics.ui_scale, native, dpi);
  const auto  menu        = UiScaleRenderFactor(graphics.ui_scale_menu, native, dpi);
  const bool  hud_changed = ui_scale_hud_factor > 0.0f && !UiScaleNear(ui_scale_hud_factor, hud);
  const auto  chat_ratio_for = [&](float hud_factor) {
    return UiScaleRenderFactor(graphics.ui_scale_side_chat, hud_factor, native) / hud_factor;
  };
  const bool custom_chat = graphics.ui_scale_side_chat > 0.0f;
  ui_scale_dock_width.restore_preferred = !custom_chat
                                          && (ui_scale_dock_width.restore_preferred || side_chat_frame_limits.frame
                                              || ui_scale_dock_width.shortcut_width.has_value());
  const bool restore_width              = ui_scale_dock_width.restore_preferred;
  auto*      manager          = custom_chat || side_chat_frame_limits.frame ? screen->frameManager() : nullptr;
  auto*      side             = manager ? manager->sideFrame() : nullptr;
  const auto root_width       = custom_chat && manager ? UiScaleRectWidth(manager->canvasRoot()) : std::nullopt;
  const bool viewport_changed = root_width && !UiScaleNear(side_chat_frame_limits.root_width, *root_width);
  const bool new_side_frame   = custom_chat && side && ui_scale_dock_width.frame.Get() != side;
  const bool dock_changed     = hud_changed || restore_width || new_side_frame || viewport_changed
                                || !UiScaleNear(ui_scale_dock_width.chat_ratio, chat_ratio_for(hud));
  auto       frames           = il2cpp::GcHandle::Strong(
      dock_changed || ui_scale_dock_width.pending ? (manager ? manager : screen->frameManager()) : nullptr);
  manager = frames.Get<UIFrameManager>();
  // The original updates the scaler's requested factor. Its canvas still uses the old logical width until Apply.
  const auto before = dock_changed ? ObserveUiScaleDockLayout(manager) : std::nullopt;
  if (before)
    CaptureUiScaleDockWidth(*before, custom_chat);
  const auto applied_hud = ApplyHudScale(scaler, hud, native);
  if (!std::isfinite(applied_hud) || applied_hud <= 0.0f)
    return;
  ui_scale_native_factor = native;
  ui_scale_menu_factor   = menu;
  ui_scale_hud_factor    = applied_hud;
  const auto chat_ratio  = chat_ratio_for(applied_hud);
  const auto bounds_units   = native / applied_hud;
  bool       bounds_changed = false;
  if (!custom_chat && side_chat_frame_limits.frame) {
    bounds_changed = RestoreSideChatFrameLimits();
  } else if (custom_chat
             && (side_chat_frame_limits.frame.Get() != side || viewport_changed
                 || !UiScaleNear(side_chat_frame_limits.units, bounds_units))) {
    if (!manager) {
      frames  = il2cpp::GcHandle::Strong(screen->frameManager());
      manager = frames.Get<UIFrameManager>();
    }
    if (manager)
      if (const auto applied_width = UiScaleRectWidth(manager->canvasRoot()))
        bounds_changed = UpdateSideChatFrameLimits(manager, bounds_units, *applied_width);
  }
  const bool apply_dock = ui_scale_dock_width.pending || restore_width || bounds_changed
                          || !UiScaleNear(ui_scale_dock_width.chat_ratio, chat_ratio);
  if (apply_dock && (!before || before->visible)) {
    if (!manager) {
      frames  = il2cpp::GcHandle::Strong(screen->frameManager());
      manager = frames.Get<UIFrameManager>();
    }
    if (const auto layout = ObserveUiScaleDockLayout(manager)) {
      if (!ui_scale_dock_width.pending)
        CaptureUiScaleDockWidth(*layout, custom_chat);
      ApplyUiScaleDockWidth(manager, *layout, before, chat_ratio, restore_width, bounds_changed);
    }
  }
  RefreshCanvasUiScales();
  if (ship_label_scale_installed)
    ShipLabelScaleFrame();
}

void ScreenManager_UpdateCanvasRootScaleFactor_Hook(auto original, ScreenManager* _this)
{
  original(_this);

  // allow_cursor = false, as in window.cc: rescaling canvases makes the game set its own cursor again.
#if _WIN32
  static auto cursor = LoadCursor(nullptr, IDC_ARROW);
  if (!Config::Get().graphics.allow_cursor)
    SetCursor(cursor);
#endif

  UpdateHudScale(_this);
  RefreshCanvasUiScaleScrollers();
}

void CanvasController_Show_Hook(auto original, CanvasController* _this, int32_t entry_point, bool instant)
{
  // Native AboutToShow can build a grid from this viewport while Visible still describes its previous state.
  // Set the geometry before that setup, then reconcile any native layout changes made during Show.
  ObserveCanvasUiScale(_this);
  original(_this, entry_point, instant);
  ObserveCanvasUiScale(_this);
  QueueCanvasUiScaleScrollerRefresh(_this);
}

bool InstallShipIconScale()
{
  il2cpp::HookSet hooks("ShipIconScale");
  IL2CPP_STAGE(hooks,
               FleetMeshSelector::Class::Method<void(FleetDeployedData*, unity::Material*, unity::Material*,
                                                     unity::Material*, bool, int32_t)>("SetActiveFleetMesh"),
               FleetMeshSelector_SetActiveFleetMesh_Hook);
  return hooks.Commit();
}

bool InstallUiScaleCatalogRefresh()
{ return EnsureShopCatalogRegeneration(); }

bool InstallShipLabelScale()
{
  ship_label_scale_installed =
      ui_scale_installed && NavigationFleetWidget::Class::HasField<"_widgetInnerParentObject", unity::GameObject*>()
      && NavigationFleetWidget::Class::HasField<"_fleetNameUIText", unity::TextMeshProUGUI*>()
      && NavigationFleetWidget::Class::HasField<"_fleetLevelUIText", unity::TextMeshProUGUI*>()
      && EnsureNavigationFleetLifecycle();
  return ship_label_scale_installed;
}

bool InstallUiScale()
{
  il2cpp::HookSet hooks("UiScale");
  IL2CPP_STAGE(hooks, SystemViewShip::Method("TryGetShipAssetBundleResource", 2),
               SystemViewShip_TryGetShipAssetBundleResource_Hook);
  IL2CPP_STAGE(hooks, ScreenManager::Class::Method("UpdateCanvasRootScaleFactor"),
               ScreenManager_UpdateCanvasRootScaleFactor_Hook);
  IL2CPP_STAGE(hooks, CanvasController::Class::Method<void(int32_t, bool)>("Show"), CanvasController_Show_Hook);
  ui_scale_installed = hooks.Commit();
  return ui_scale_installed;
}
} // namespace

void BindShipLabelScale(NavigationFleetWidget* widget)
{
  if (!ship_label_scale_installed)
    return;

  const auto alive = unity::TryAlive(widget);
  if (alive && !alive.value)
    return;
  auto [it, inserted] = ship_label_scales.try_emplace(widget);
  auto& binding       = it->second;
  if (inserted || binding.widget.Get() != widget) {
    RetireShipLabel(binding.target);
    binding = {il2cpp::GcHandle::Weak(widget), {}};
  }
  if (!binding.widget || (alive && !RefreshShipLabelBinding(widget, binding.target, ShipLabelMultiplier())))
    ship_label_scales.erase(it);
}

void ReleaseShipLabelScale(NavigationFleetWidget* widget)
{
  if (!ship_label_scale_installed)
    return;
  const auto found = ship_label_scales.find(widget);
  if (found == ship_label_scales.end() || found->second.widget.Get() != widget)
    return;
  RetireShipLabel(found->second.target);
  ship_label_scales.erase(found);
}

UiScaleContext CurrentUiScaleContext()
{
  auto sections = il2cpp::GcHandle::Strong(Hub::Sections());
  if (!sections)
    return {};
  const auto current  = sections.Get<SectionManager>()->TryCall<"get_CurrentSection", SectionID>();
  const auto changing = sections.Get<SectionManager>()->TryIsSectionChangeInProgress();
  if (!current || !changing || changing.value || current.value == SectionID::AppInit)
    return {};

  const auto section = static_cast<int32_t>(current.value);
  // The section owns the activity. Only active, authored-exclusive Dialog/Error canvases override it;
  // loading screens, toasts and system-entry banners do not acquire shortcut ownership by drawing above it.
  for (const auto priority : {5, 2}) {
    const auto dialog = UiScaleDialogId(priority);
    if (!dialog)
      return {};
    if (dialog.value != 0)
      return {UiScaleGroup::Menu, section, dialog.value};
  }
  const bool hud = Hub::IsInSystemOrGalaxyOrStarbase(current.value) || current.value == SectionID::Starbase_Planetary;
  return {hud ? UiScaleGroup::Hud : UiScaleGroup::Menu, section, 0};
}

// Claims rebuild an already visible catalog and silently restore its scroll position. The shared native hook
// queues the same settled correction used after menu Show, without owning another detour or moving the viewport.
void UiScaleCatalogRegenerated(ShopListScrollerViewController* controller)
{
  if (!Config::Get().patches.uiscalehooks)
    return;
  const auto observed = CanvasController::TryOf(controller);
  auto       canvas   = il2cpp::GcHandle::Strong(observed ? observed.value : nullptr);
  if (canvas && unity::Alive(canvas.Get<CanvasController>())
      && QueueCanvasUiScaleScrollerRefresh(canvas.Get<CanvasController>(), /*catalog_rebuilt=*/true))
    spdlog::debug("[UiScaleCatalogRefresh] catalog regenerated; recycler refresh queued for {}",
                  il2cpp::ToUtf8(canvas.Get<CanvasController>()->name()));
}

void AdjustUiScale(bool up, UiScaleGroup group)
{
  if (group == UiScaleGroup::None)
    return;
  const bool menu     = group == UiScaleGroup::Menu;
  auto&      graphics = Config::Get().graphics;
  auto&      scale    = menu ? graphics.ui_scale_menu : graphics.ui_scale;
  auto       next     = scale;
  float      dpi      = 0.0f;
  if (next == 0.0f) {
    if (ui_scale_native_factor <= 0.0f)
      return;
    // A shortcut can be the first consumer after native scaling. Refresh before deriving the saved step.
    dpi = WindowDpiScale(true);
    if (!std::isfinite(dpi) || dpi <= 0.0f)
      return;
    next = ui_scale_native_factor / dpi;
  }
  const auto change = gameplay_settings::AdjustScale(
      next, graphics.ui_scale_step, up, menu ? gameplay_settings::Scale::Menu : gameplay_settings::Scale::Interface,
      SaveUiScaleValue);
  if (!change.applied)
    return;
  if (dpi == 0.0f)
    dpi = WindowDpiScale(true);
  ui_scale_refresh_dpi = false;
  scale = next;
  spdlog::info("[UiScale] {} scale {} -> {} (asked {}), DPI scale {}", menu ? "Menu" : "HUD", change.previous,
               change.value, change.requested, dpi);
}

void AdjustUiShipScale(bool up)
{
  if (!ui_scale_loaded_ship_multiplier)
    UiScaleShipFrame();
  const auto& graphics = Config::Get().graphics;
  auto        next     = UiScaleShipMultiplier(graphics.ui_scale_ship);
  const auto  change = gameplay_settings::AdjustScale(next, graphics.ui_scale_step, up, gameplay_settings::Scale::Ship,
                                                      SaveUiScaleValue);
  if (!change.applied)
    return;
  Config::Get().graphics.ui_scale_ship = next;
  spdlog::info("[UiScale] ship scale {} -> {} (asked {})", change.previous, change.value, change.requested);
  UiScaleShipFrame();
}

bool SetUiShipScale(float value)
{
  if (!std::isfinite(value) || value <= 0.0f)
    return false;
  if (!ui_scale_loaded_ship_multiplier)
    UiScaleShipFrame();
  Config::Get().graphics.ui_scale_ship = value;
  UiScaleShipFrame();
  return true;
}

void AdjustUiShipIconScale(bool up)
{
  auto&      graphics = Config::Get().graphics;
  auto       next     = UiScaleShipMultiplier(graphics.ui_scale_ship_icon);
  const auto change   = gameplay_settings::AdjustScale(next, graphics.ui_scale_step, up,
                                                       gameplay_settings::Scale::ShipIcon, SaveUiScaleValue);
  if (!change.applied)
    return;
  graphics.ui_scale_ship_icon = next;
  spdlog::info("[ShipIconScale] {} -> {} (asked {})", change.previous, change.value, change.requested);
  ShipIconScaleFrame();
}

void AdjustUiShipLabelScale(bool up)
{
  auto&      graphics = Config::Get().graphics;
  auto       next     = graphics.ui_scale_ship_label;
  if (!std::isfinite(next) || next <= 0.0f) {
    if (ui_scale_native_factor <= 0.0f || ui_scale_hud_factor <= 0.0f)
      return;
    // Start at the rendered HUD size in units of the native scale, including the applied DPI.
    next = ui_scale_hud_factor / ui_scale_native_factor;
    if (!std::isfinite(next) || next <= 0.0f)
      return;
  }
  const auto change   = gameplay_settings::AdjustScale(next, graphics.ui_scale_step, up,
                                                       gameplay_settings::Scale::ShipLabel, SaveUiScaleValue);
  if (!change.applied)
    return;
  graphics.ui_scale_ship_label = next;
  spdlog::info("[ShipLabelScale] {} -> {} (asked {})", change.previous, change.value, change.requested);
  ShipLabelScaleFrame();
}

void AdjustUiSideChatScale(bool up)
{
  if (!ui_scale_installed || ui_scale_native_factor <= 0.0f || ui_scale_hud_factor <= 0.0f)
    return;
  auto& graphics = Config::Get().graphics;
  // The dock can constrain the saved size. Step from what the player is seeing.
  const auto fit  = CurrentSideChatFit();
  const auto units = ui_scale_hud_factor / ui_scale_native_factor;
  auto       next = graphics.ui_scale_side_chat;
  if (fit && fit->fitted)
    next = fit->ratio * units;
  else if (next == 0.0f)
    next = units;
  if (fit && UiScaleNear(next, fit->limits.minimum))
    next = fit->limits.minimum;
  if (fit && UiScaleNear(next, fit->limits.maximum))
    next = fit->limits.maximum;
  const auto change =
      gameplay_settings::AdjustScale(next, graphics.ui_scale_step, up, gameplay_settings::Scale::SideChat,
                                     SaveUiScaleValue, fit ? fit->limits : gameplay_settings::ScaleLimits{});
  if (!change.applied)
    return;
  if (fit && fit->fitted) {
    // Subsequent steps use the fitted geometry. Follow HUD restores the dock's original preference.
    ui_scale_dock_width.chat_ratio     = fit->ratio;
    ui_scale_dock_width.shortcut_width = fit->width / fit->ratio;
    ui_scale_dock_width.applied        = fit->width;
  }
  graphics.ui_scale_side_chat = next;
  spdlog::info("[UiScale] side chat scale {} -> {} (asked {})", change.previous, change.value, change.requested);
}

void UiScaleChatWidthInitialized(float width)
{
  ui_scale_dock_width           = {};
  ui_scale_dock_width.preferred = width;
}

const Feature kUiScale{"UiScale",    &Config::Patches::uiscalehooks, InstallUiScale,
                       UiScaleFrame, InstallRequirement::kOptional,  ResetUiScaleState};
const Feature kShipIconScale{"ShipIconScale", &Config::Patches::shipiconscalehooks, InstallShipIconScale,
                             ShipIconScaleFrame};
const Feature kShipLabelScale{"ShipLabelScale",    &Config::Patches::uiscalehooks, InstallShipLabelScale,
                              ShipLabelScaleFrame, InstallRequirement::kOptional,  ResetShipLabelScales};
const Feature kUiScaleCatalogRefresh{"UiScaleCatalogRefresh", &Config::Patches::uiscalehooks,
                                     InstallUiScaleCatalogRefresh};
