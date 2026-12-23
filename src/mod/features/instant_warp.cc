// Resolve the warp-or-jump prompt from ship rules, travel time and the configured default.
// Preview the choice on the system card and let the shortcut cycle the default.

#include "config.h"
#include "features/features.h"
#include "runtime_config.h"
#include "settings/basic_gameplay_settings.h"
#include "text.h"
#include "warp_click_intent.h"

#include "game/fleet.h"
#include "game/navigation.h"
#include "game/ui.h"
#include "game/viewers.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/input.h>
#include <unity/tracker.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace
{
// Indexed by InstantWarpConfirmation, for the log.
constexpr auto& kInstantWarpNames = gameplay_settings::warp_names;

WarpClickIntent warp_click_intent;

template <class T> il2cpp::GcHandle InstantWarpRoot(const il2cpp::CallResult<T*>& observed)
{
  auto result = observed && observed.value ? il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(observed.value))
                                           : il2cpp::GcHandle{};
  if constexpr (requires { T::Class::Raw(); }) {
    if (result && !result.template Get<il2cpp::Object>()->template Is<T>())
      result.Reset();
  }
  return result;
}

bool WarpChoiceModifierHeld()
{
  unity::Key::Poll();
  // This modifier qualifies a native mouse click and requests its confirmation prompt.
#if __APPLE__
  return unity::Key::Pressed(unity::KeyCode::LeftCommand) || unity::Key::Pressed(unity::KeyCode::RightCommand);
#else
  return unity::Key::Pressed(unity::KeyCode::LeftControl) || unity::Key::Pressed(unity::KeyCode::RightControl);
#endif
}

void NavigationManager_OnMoveFleetAction_ChoiceHook(auto original, NavigationManager* _this,
                                                    il2cpp::Nullable<unity::Vector3> position, int64_t node_id,
                                                    int64_t fleet_id, bool force_move)
{
  const bool modifier = WarpChoiceModifierHeld();
  const bool ask      = modifier && (unity::Input::GetMouseButton(0) || unity::Input::GetMouseButtonUp(0));
  // Clear even for ordinary/invalid moves, before any managed call can reenter.
  warp_click_intent.Begin(ask, fleet_id, node_id);
  if (ask && fleet_id == -1) {
    auto       manager  = il2cpp::GcHandle::Strong(FleetsManager::Instance());
    const auto selected = manager ? manager.Get<FleetsManager>()->TryCall<"GetSelectedFleetData", FleetPlayerData*>()
                                  : il2cpp::CallResult<FleetPlayerData*>{};
    auto       fleet    = il2cpp::GcHandle::Strong(selected ? selected.value : nullptr);
    const auto id       = fleet ? planned_warp_binding::Scalar<"get_Id", int64_t>(fleet.Get<FleetPlayerData>())
                                : il2cpp::CallResult<int64_t>{};
    warp_click_intent.Begin(true, id ? id.value : 0, node_id);
  }
  spdlog::debug("[InstantWarp] move modifier={} ask={} fleet={} node={} pending_fleet={} unmatched={}", modifier, ask,
                fleet_id, node_id, warp_click_intent.fleet, warp_click_intent.unmatched);
  original(_this, position, node_id, fleet_id, force_move);
}

bool ConsumeWarpChoice(CourseData* course)
{
  // Detach the intent before acquiring managed references or invoking getters.
  auto pending = std::exchange(warp_click_intent, {});
  if (!pending.fleet || pending.unmatched) {
    const bool ask = pending.Consume(false, 0, 0);
    spdlog::debug("[InstantWarp] consume no matched identity ask={}", ask);
    return ask;
  }
  auto       root   = il2cpp::GcHandle::Strong(course);
  const auto fleet  = root ? root.Get<CourseData>()->TryFleetId() : il2cpp::CallResult<int64_t>{};
  const auto target = root ? root.Get<CourseData>()->TryTarget() : il2cpp::CallResult<CourseNode*>{};
  auto       node   = il2cpp::GcHandle::Strong(target ? target.value : nullptr);
  const auto id     = node ? node.Get<CourseNode>()->TryId() : il2cpp::CallResult<int64_t>{};
  const bool ask    = pending.Consume(fleet && id, fleet ? fleet.value : 0, id ? id.value : 0);
  spdlog::debug("[InstantWarp] consume observed={} fleet={} node={} ask={}", bool(fleet && id), fleet ? fleet.value : 0,
                id ? id.value : 0, ask);
  return ask;
}

// --- Course prompt ---

auto SnapshotInstantWarpPolicy()
{
  const auto& ui = Config::Get().ui;
  return std::tuple{ui.auto_confirm_instant_warp, ui.instant_warp_jump_after,
                    std::pair{ui.instant_warp_always_ask.all, ui.instant_warp_always_ask.names},
                    std::pair{ui.instant_warp_auto_jump.all, ui.instant_warp_auto_jump.names},
                    std::pair{ui.instant_warp_auto_warp.all, ui.instant_warp_auto_warp.names}};
}

bool LongWarp(float seconds, int threshold)
{ return threshold > 0 && std::isfinite(seconds) && double(seconds) >= threshold; }

// Resolve explicit rules first. Do not inspect the route or its cost unless the timer can change this answer.
InstantWarpConfirmation ResolveConfirmation(FleetPlayerData* fleet, auto timed_jump)
{
  auto source = fleet ? il2cpp::GcHandle::Strong(fleet) : il2cpp::GcHandle{};
  if (!source)
    return InstantWarpConfirmation::kNone;
  const auto  name    = source.Get<FleetPlayerData>()->DisplayName();
  const auto& ui      = Config::Get().ui;
  const auto  words   = ShipNameWords(name);
  const auto  matches = [&words, &name](const ShipFilter& filter) -> std::optional<bool> {
    if (filter.all)
      return true;
    if (filter.names.empty())
      return false;
    // A named policy cannot be ruled out using an unavailable localization.
    if (name.empty())
      return std::nullopt;
    return std::ranges::any_of(filter.names, [&](const auto& pattern) { return ShipNameMatches(words, pattern); });
  };
  for (const auto [filter, action] : {std::pair{&ui.instant_warp_always_ask, InstantWarpConfirmation::kNone},
                                      std::pair{&ui.instant_warp_auto_jump, InstantWarpConfirmation::kJump},
                                      std::pair{&ui.instant_warp_auto_warp, InstantWarpConfirmation::kWarp}}) {
    const auto match = matches(*filter);
    if (!match)
      return InstantWarpConfirmation::kNone;
    if (*match)
      return action;
  }
  const auto fallback  = ui.auto_confirm_instant_warp;
  const auto threshold = ui.instant_warp_jump_after;
  if (threshold > 0 && fallback != InstantWarpConfirmation::kJump && timed_jump(threshold))
    return InstantWarpConfirmation::kJump;
  return fallback;
}

struct InstantWarpCourseFleet {
  il2cpp::GcHandle fleet;
  int64_t          recovered_id = 0;
};

InstantWarpCourseFleet ReadInstantWarpCourseFleet(CourseData* course)
{
  const auto observed = course->TryCall<"get_PlayerFleet", FleetPlayerData*>();
  if (!observed)
    return {};
  if (observed.value)
    return {InstantWarpRoot(observed), 0};

  // Native cached/deployed courses can omit PlayerFleet, including after a
  // manual choice. Resolve their exact FleetID, never the current selection.
  const auto id = course->TryFleetId();
  if (!id || id.value <= 0)
    return {};
  auto manager = InstantWarpRoot(FleetsManager::Class::TryCall<"get_Instance", FleetsManager*>());
  auto fleet =
      manager ? InstantWarpRoot(
                    manager.Get<FleetsManager>()->TryCall<"GetFleetPlayerData", FleetPlayerData*(int64_t)>(id.value))
              : il2cpp::GcHandle{};
  const auto actual = fleet ? fleet.Get<FleetPlayerData>()->TryId() : il2cpp::CallResult<int64_t>{};
  if (!actual || actual.value != id.value)
    return {};
  spdlog::debug("[InstantWarp] resolved omitted PlayerFleet using course fleet={}", id.value);
  return {std::move(fleet), id.value};
}

void CoursePromptPopupViewController_AboutToShow_Hook(auto original, CoursePromptPopupViewController* _this)
{
  original(_this);
  auto owner = il2cpp::GcHandle::Strong(_this);
  auto widget =
      owner ? InstantWarpRoot(owner.Get<CoursePromptPopupViewController>()->TryPopupWidget()) : il2cpp::GcHandle{};
  auto context =
      widget ? InstantWarpRoot(
                   widget.Get<CoursePromptPopupWidget>()->TryCall<"get_Context", CoursePromptPopupDataContext*>())
             : il2cpp::GcHandle{};
  auto course =
      context ? InstantWarpRoot(context.Get<CoursePromptPopupDataContext>()->TryCourseData()) : il2cpp::GcHandle{};
  const bool ask = ConsumeWarpChoice(course.Get<CourseData>());
  const auto instant =
      context ? context.Get<CoursePromptPopupDataContext>()->TryHasInstantWarp() : il2cpp::CallResult<bool>{};
  spdlog::debug("[InstantWarp] popup ask={} owner={} widget={} context={} course={} instant_known={} instant={}", ask,
                bool(owner), bool(widget), bool(context), bool(course), bool(instant), instant && instant.value);
  if (ask || !instant || !instant.value || !course)
    return;
  auto source = ReadInstantWarpCourseFleet(course.Get<CourseData>());
  if (!source.fleet)
    return;
  const auto policy = SnapshotInstantWarpPolicy();
  il2cpp::GcHandle jump_button, jump_costs;
  const auto       action = ResolveConfirmation(source.fleet.Get<FleetPlayerData>(), [&](int threshold) {
    const auto duration = course.Get<CourseData>()->TryTotalDuration();
    if (!duration || !LongWarp(duration.value, threshold)
        || !context.Get<CoursePromptPopupDataContext>()->InWarpRange())
      return false;
    jump_button = il2cpp::GcHandle::Strong(widget.Get<CoursePromptPopupWidget>()->instantWarpButtonContext());
    if (!jump_button || !jump_button.Get<il2cpp::Object>()->Is<GenericButtonContext>()
        || !jump_button.Get<GenericButtonContext>()->Interactable())
      return false;
    jump_costs = il2cpp::GcHandle::Strong(context.Get<CoursePromptPopupDataContext>()->InstantWarpCost());
    return jump_costs && ResourcesUtilities::CanAfford(jump_costs.Get<ServerManagedReference>());
  });
  spdlog::debug("[InstantWarp] policy action={}", kInstantWarpNames[std::to_underlying(action)]);
  if (action == InstantWarpConfirmation::kNone)
    return;
  // Localization and managed getters can reenter. Never answer a different
  // popup, rebound context, course or fleet using the earlier decision.
  auto       current_fleet = ReadInstantWarpCourseFleet(course.Get<CourseData>());
  const auto current_id = source.recovered_id ? course.Get<CourseData>()->TryFleetId() : il2cpp::CallResult<int64_t>{};
  const auto current_fleet_id           = source.recovered_id && current_fleet.fleet
                                              ? current_fleet.fleet.Get<FleetPlayerData>()->TryId()
                                              : il2cpp::CallResult<int64_t>{};
  const bool recovered_identity_matches = !source.recovered_id
                                          || (current_id && current_id.value == source.recovered_id && current_fleet_id
                                              && current_fleet_id.value == source.recovered_id);
  // The recovery lookup can itself reenter. Observe the popup's binding after
  // all policy/fleet lookups, not before them.
  const auto current_context =
      widget.Get<CoursePromptPopupWidget>()->TryCall<"get_Context", CoursePromptPopupDataContext*>();
  // Affordability and fleet lookups can disable the same button or change a route in place.
  if (action == InstantWarpConfirmation::kJump && jump_costs) {
    const auto duration = course.Get<CourseData>()->TryTotalDuration();
    if (!duration || !LongWarp(duration.value, std::get<1>(policy))
        || !jump_button.Get<GenericButtonContext>()->Interactable())
      return;
  }
  const auto current_widget  = owner.Get<CoursePromptPopupViewController>()->TryPopupWidget();
  const auto current_course  = context.Get<CoursePromptPopupDataContext>()->TryCourseData();
  const auto current_instant = context.Get<CoursePromptPopupDataContext>()->TryHasInstantWarp();
  if (!current_widget || current_widget.value != widget.Get<CoursePromptPopupWidget>() || !current_context
      || current_context.value != context.Get<CoursePromptPopupDataContext>() || !current_course
      || current_course.value != course.Get<CourseData>() || !current_fleet.fleet
      || current_fleet.fleet.Get() != source.fleet.Get() || !recovered_identity_matches || !current_instant
      || !current_instant.value || SnapshotInstantWarpPolicy() != policy) {
    spdlog::debug("[InstantWarp] popup changed during policy resolution; keeping native choice");
    return;
  }
  // The same popup can be rebound in place during a managed affordability or fleet lookup.
  if (action == InstantWarpConfirmation::kJump && jump_costs
      && (jump_costs.Get() != context.Get<CoursePromptPopupDataContext>()->InstantWarpCost()
          || jump_button.Get() != widget.Get<CoursePromptPopupWidget>()->instantWarpButtonContext()
          || !context.Get<CoursePromptPopupDataContext>()->InWarpRange()))
    return;
  spdlog::debug("[InstantWarp] answering the prompt with {}", kInstantWarpNames[std::to_underlying(action)]);
  switch (action) {
    case InstantWarpConfirmation::kWarp:
      widget.Get<CoursePromptPopupWidget>()->InitiateRegularWarp();
      break;
    case InstantWarpConfirmation::kJump:
      widget.Get<CoursePromptPopupWidget>()->OnInstantWarpButtonClick();
      break;
    case InstantWarpConfirmation::kNone:
      break;
  }
}

// --- System card label ---
//
// The system card's visit button reads WARP or JUMP when auto-confirm would pick one. This runs on the frame tick
// rather than another UI detour, and only overrides the label text: never the button's context, timer, resource
// cost, or click handler.

std::optional<std::string> CurrentLabelText(TextLocalizer* label)
{
  const auto observed = label->TryCall<"CurrentText", Il2CppString*>();
  auto       root     = InstantWarpRoot(observed);
  return root ? std::optional{il2cpp::ToUtf8(reinterpret_cast<Il2CppString*>(root.Get()))} : std::nullopt;
}

// The label text this file set, so it is only cleared while it still reads that.
struct OwnedLabel {
  il2cpp::GcHandle handle;
  std::string      text;

  TextLocalizer* Get() const
  { return handle.Get<TextLocalizer>(); }

  // A reload owns the UI teardown; only discard our custody and text comparison.
  void Forget()
  {
    handle.Reset();
    text.clear();
  }

  void Clear()
  {
    auto       source   = Get() ? il2cpp::GcHandle::Strong(Get()) : il2cpp::GcHandle{};
    auto*      label    = source.Get<TextLocalizer>();
    const auto previous = std::exchange(text, {});
    handle.Reset();
    const auto overridden = unity::Alive(label) ? label->TryTextOverride() : il2cpp::CallResult<bool>{};
    if (!previous.empty() && overridden && overridden.value && CurrentLabelText(label) == previous)
      (void)label->TryCall<"ClearTextOverride", void>();
  }

  void Apply(TextLocalizer* label, const char* desired)
  {
    auto source = label ? il2cpp::GcHandle::Strong(label) : il2cpp::GcHandle{};
    if (!source || !desired) {
      Clear();
      return;
    }
    if (Get() != label) {
      Clear();
      // Don't take ownership from an existing text override.
      const auto overridden = label->TryTextOverride();
      if (!overridden || overridden.value)
        return;
      handle = il2cpp::GcHandle::Weak(label);
      if (!handle)
        return;
    }
    const auto overridden = label->TryTextOverride();
    const auto current    = CurrentLabelText(label);
    if (!overridden || !current || (!text.empty() && overridden.value && *current != text)
        || (text.empty() && overridden.value)) {
      Clear();
      return;
    }
    if (text == desired && overridden.value && *current == desired)
      return;
    auto* value      = il2cpp::NewString(desired);
    auto  value_root = value ? il2cpp::GcHandle::Strong(reinterpret_cast<Il2CppObject*>(value)) : il2cpp::GcHandle{};
    if (value_root
        && label->TryCall<"OverrideLocalizedText", void(Il2CppString*)>(
            reinterpret_cast<Il2CppString*>(value_root.Get())))
      text = desired;
    else
      Clear();
  }
};
// Never destroyed: freeing a GC handle in a static destructor can run after the runtime has shut down.
auto& action_label = *new OwnedLabel;

void ResetInstantWarp()
{
  warp_click_intent = {};
  action_label.Forget();
}

void InstantWarpFrame()
{
  // Ten times a second is quick enough for a label.
  static Throttle throttle(std::chrono::milliseconds(100));
  if (!throttle.Due())
    return;

  if (WarpChoiceModifierHeld()) {
    action_label.Clear(); // Native localized Set Course text while requesting a choice.
    return;
  }

  // Skip fleet lookups when every prompt resolves to ask.
  const auto& ui    = Config::Get().ui;
  const auto  empty = [](const ShipFilter& filter) { return !filter.all && filter.names.empty(); };
  if (ui.auto_confirm_instant_warp == InstantWarpConfirmation::kNone && empty(ui.instant_warp_auto_jump)
      && empty(ui.instant_warp_auto_warp) && ui.instant_warp_jump_after <= 0) {
    action_label.Clear();
    return;
  }

  auto*       observed_widget = unity::Newest<StarNodeObjectViewerWidget>();
  auto        widget          = observed_widget ? il2cpp::GcHandle::Strong(observed_widget) : il2cpp::GcHandle{};
  auto        button          = widget && unity::Alive(widget.Get<StarNodeObjectViewerWidget>())
                                        && widget.Get<StarNodeObjectViewerWidget>()->isActiveAndEnabled()
                                    ? InstantWarpRoot(widget.Get<StarNodeObjectViewerWidget>()->TryVisitButton())
                                    : il2cpp::GcHandle{};
  const char* desired         = nullptr;
  // The ordinary visit path uses the currently selected fleet. The card's cached popup CourseData is only filled on
  // click, so it cannot preview. Toll and wormhole buttons confirm their own way and keep the game's text.
  if (button && unity::Alive(button.Get<GenericButtonWidget>())
      && button.Get<GenericButtonWidget>()->isActiveAndEnabled() && button.Get<GenericButtonWidget>()->Interactable()) {
    auto fleets     = InstantWarpRoot(FleetsManager::Class::TryCall<"get_Instance", FleetsManager*>());
    auto deployment = InstantWarpRoot(DeploymentManager::Class::TryCall<"get_Instance", DeploymentManager*>());
    auto fleet = fleets && unity::Alive(fleets.Get<FleetsManager>())
                     ? InstantWarpRoot(fleets.Get<FleetsManager>()->TryCall<"GetSelectedFleetData", FleetPlayerData*>())
                     : il2cpp::GcHandle{};
    const auto has_instant =
        fleet && deployment && unity::Alive(deployment.Get<DeploymentManager>())
            ? deployment.Get<DeploymentManager>()->TryCall<"HasInstantWarpAbility", bool(FleetPlayerData*)>(
                  fleet.Get<FleetPlayerData>())
            : il2cpp::CallResult<bool>{};
    if (has_instant && has_instant.value) {
      // The native cost and jump button are only available on the ensuing prompt.
      const auto preview = ResolveConfirmation(fleet.Get<FleetPlayerData>(), [&](int threshold) {
        auto view = InstantWarpRoot(
            widget.Get<StarNodeObjectViewerWidget>()->TryCall<"get_CanvasContext", NavigationInteractionUIContext*>());
        return view && LongWarp(view.Get<NavigationInteractionUIContext>()->TimeToPosition(), threshold);
      });
      switch (preview) {
        case InstantWarpConfirmation::kWarp:
          desired = "WARP";
          break;
        case InstantWarpConfirmation::kJump:
          desired = "JUMP";
          break;
        case InstantWarpConfirmation::kNone:
          break;
      }
      const auto current = fleets.Get<FleetsManager>()->TryCall<"GetSelectedFleetData", FleetPlayerData*>();
      if (!current || current.value != fleet.Get<FleetPlayerData>())
        desired = nullptr;
    }
  }
  if (desired) {
    const auto current_button = widget.Get<StarNodeObjectViewerWidget>()->TryVisitButton();
    if (unity::Newest<StarNodeObjectViewerWidget>() != widget.Get<StarNodeObjectViewerWidget>() || !current_button
        || current_button.value != button.Get<GenericButtonWidget>())
      desired = nullptr;
  }
  auto label = desired ? InstantWarpRoot(button.Get<GenericButtonWidget>()->TryMainText()) : il2cpp::GcHandle{};
  action_label.Apply(unity::Alive(label.Get<TextLocalizer>()) ? label.Get<TextLocalizer>() : nullptr, desired);
}

bool InstallInstantWarp()
{
  if (!unity::Input::MouseButtonStateAvailable()) {
    spdlog::warn("[InstantWarp] modified-click input unavailable; native choice retained");
    return false;
  }
  il2cpp::HookSet hooks("InstantWarp");
  IL2CPP_STAGE(hooks, NavigationManager::MoveFleetActionMethod(), NavigationManager_OnMoveFleetAction_ChoiceHook);
  IL2CPP_STAGE(hooks, CoursePromptPopupViewController::Class::Method("AboutToShow", 0),
               CoursePromptPopupViewController_AboutToShow_Hook);
  return hooks.Commit();
}
} // namespace

void CycleInstantWarpConfirmation()
{
  auto& setting = Config::Get().ui.auto_confirm_instant_warp;
  static_assert(std::to_underlying(InstantWarpConfirmation::kNone) == 0
                && std::to_underlying(InstantWarpConfirmation::kWarp) == 1
                && std::to_underlying(InstantWarpConfirmation::kJump) == 2);
  if (!gameplay_settings::CycleWarp(setting, [](const gameplay_settings::Key& key, std::string value) {
        runtime_config::SaveSetting(key.section, key.name, std::move(value), key.delay);
      }))
    return;
  spdlog::info("[InstantWarp] answering prompts with {}", kInstantWarpNames[std::to_underlying(setting)]);
}

// Always installed: its only hook answers a prompt the player asked the mod to answer.
const Feature kInstantWarp{
    "InstantWarp", nullptr, InstallInstantWarp, InstantWarpFrame, InstallRequirement::kOptional, ResetInstantWarp};
