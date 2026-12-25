// The selected fleet and the target viewers in space: selecting ships with the number keys, Discovery towing
// with Shift+ship, engaging, scanning,
// mining, queueing, warping, recalling and repairing from the keyboard, dismissing viewers with Escape, opening a
// target's cargo when it is scanned, the action queue switch, re-enabling ability buttons whose cooldown ended,
// and [ui] hide_instant_repair_button.

#include "config.h"
#include "discovery_tow_policy.h"
#include "features/base_card.h"
#include "features/features.h"
#include "features/mining_preview.h"
#include "planned_system_warp_policy.h"
#include "runtime_config.h"
#include "settings/basic_gameplay_settings.h"
#include "shortcuts.h"

#include "game/app.h"
#include "game/base_card.h"
#include "game/chat.h"
#include "game/fleet.h"
#include "game/mining_preview.h"
#include "game/navigation.h"
#include "game/queues.h"
#include "game/ui.h"
#include "game/viewers.h"

#include <il2cpp/hook.h>
#include <spdlog/spdlog.h>
#include <unity/application.h>
#include <unity/input.h>
#include <unity/tracker.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
// --- Instant Repair button ---

struct InstantRepairControl {
  il2cpp::GcHandle widget, button, group;
  bool             applying = false;
};
struct InstantRepairState {
  std::vector<std::shared_ptr<InstantRepairControl>> controls;
  bool                                               last_hidden = false;
};
InstantRepairState& RepairButtonState()
{
  // Weak roots are retired on the game thread, never from static destruction after runtime shutdown.
  static auto* state = new InstantRepairState;
  return *state;
}
std::shared_ptr<InstantRepairControl> RepairButtonControl(ActionElementWidget* widget, bool create)
{
  auto& controls = RepairButtonState().controls;
  std::erase_if(controls, [](const auto& row) { return !row->widget.Get(); });
  for (const auto& row : controls)
    if (row->widget.Get() == widget)
      return row;
  if (!create)
    return {};
  auto row    = std::make_shared<InstantRepairControl>();
  row->widget = il2cpp::GcHandle::Weak(widget);
  if (!row->widget)
    return {};
  controls.push_back(row);
  return row;
}
void RestoreRepairButton(const std::shared_ptr<InstantRepairControl>& row)
{
  auto group = il2cpp::GcHandle::Strong(row->group.Get());
  if (unity::Alive(group.Get()))
    group.Get<unity::CanvasGroup>()->SetHidden(false);
}
void ApplyRepairButton(ActionElementWidget* widget)
{
  auto row = RepairButtonControl(widget, true);
  if (!row || std::exchange(row->applying, true))
    return;
  struct Finish {
    InstantRepairControl& row;
    ~Finish()
    { row.applying = false; }
  } finish{*row};
  auto widget_root = il2cpp::GcHandle::Strong(widget);
  if (!widget_root || !unity::Alive(widget))
    return;
  const auto intent = Config::Get().ui.hide_instant_repair_button ? widget->TryHasOrdinaryInstantRepairIntent()
                                                                  : il2cpp::CallResult<bool>{true, false};
  if (!intent || !intent.value) {
    RestoreRepairButton(row); // Failed observations never hide an unqualified action.
    return;
  }
  auto button = il2cpp::GcHandle::Strong(widget->instantButton());
  if (!button || !unity::Alive(button.Get())) {
    RestoreRepairButton(row);
    return;
  }
  auto group = il2cpp::GcHandle::Strong(row->group.Get());
  if (row->button.Get() != button.Get() || !unity::Alive(group.Get())) {
    RestoreRepairButton(row);
    if (unity::Alive(group.Get()))
      unity::Destroy(group.Get());
    row->group.Reset();
    row->button.Reset();
    const auto object      = button.Get<GenericButtonWidget>()->TryCall<"get_gameObject", unity::GameObject*>();
    auto       object_root = il2cpp::GcHandle::Strong(object ? object.value : nullptr);
    if (!object_root || !unity::Alive(object_root.Get()))
      return;
    // Add our own group; never overwrite the game's group, activeSelf, context or animation state. Neutralizing
    // this extra group restores native visibility, including native-hidden buttons and pooled/rebound widgets.
    group = il2cpp::GcHandle::Strong(object_root.Get<unity::GameObject>()->AddComponent<unity::CanvasGroup>());
    if (!group || !unity::Alive(group.Get()))
      return;
    row->button = il2cpp::GcHandle::Weak(button.Get());
    row->group  = il2cpp::GcHandle::Weak(group.Get());
    if (!row->button || !row->group) {
      group.Get<unity::CanvasGroup>()->SetHidden(false);
      unity::Destroy(group.Get());
      return;
    }
  }
  if (!group.Get<unity::CanvasGroup>()->SetHidden(true))
    group.Get<unity::CanvasGroup>()->SetHidden(false);
}
void ActionElementWidget_SetUpInstantButton_Hook(auto original, ActionElementWidget* _this)
{
  original(_this);
  ApplyRepairButton(_this);
}
void ActionElementWidget_ClearWidgetData_RepairHook(auto original, ActionElementWidget* _this)
{
  if (auto row = RepairButtonControl(_this, false))
    RestoreRepairButton(row);
  original(_this);
}
void InstantRepairButtonFrame()
{
  auto&      state  = RepairButtonState();
  const bool hidden = Config::Get().ui.hide_instant_repair_button;
  if (std::exchange(state.last_hidden, hidden) == hidden)
    return;
  // Only a setting change visits the known controls. Normal frames do no game lookups or hierarchy scans.
  std::vector<il2cpp::GcHandle> widgets;
  for (const auto& row : state.controls) {
    auto root = il2cpp::GcHandle::Strong(row->widget.Get());
    if (root)
      widgets.push_back(std::move(root));
  }
  for (const auto& root : widgets)
    if (unity::Alive(root.Get()))
      ApplyRepairButton(root.Get<ActionElementWidget>());
}
bool InstallInstantRepairButton()
{
  if (!unity::CanvasGroup::Available()) {
    spdlog::warn("[InstantRepairButton] control visibility binding unavailable; keeping native buttons");
    return false;
  }
  const auto setup = il2cpp::CheckedEntry(ActionElementWidget::Class::Method<void()>("SetUpInstantButton"));
  const auto clear = il2cpp::CheckedEntry(ActionElementWidget::Class::Method<void()>("ClearWidgetData"));
  if (!setup || !clear || setup == clear)
    return false;
  il2cpp::HookSet hooks("InstantRepairButton");
  IL2CPP_STAGE_AT(hooks, setup, ActionElementWidget_SetUpInstantButton_Hook);
  IL2CPP_STAGE_AT(hooks, clear, ActionElementWidget_ClearWidgetData_RepairHook);
  return hooks.Commit();
}

// --- Fleet actions ---

struct FleetPress {
  bool primary       = false;
  bool secondary     = false;
  bool queue         = false;
  bool queue_clear   = false;
  bool recall        = false;
  bool recall_cancel = false;
  bool repair        = false;

  bool Any() const
  { return primary || secondary || queue || queue_clear || recall || recall_cancel || repair; }
};

// A shared chord resolves to one action. Add belongs to the card's POI even before a battle target exists.
enum class DeferredAction { Add, Engage, EngageStation };
struct FleetTarget {
  Il2CppObject* object = nullptr;
  int64_t       id     = 0;
};
struct DeferredFleetPress {
  DeferredAction   action;
  int32_t          frame;
  int64_t          fleet_id, target_id;
  il2cpp::GcHandle fleet, viewer, target;
  il2cpp::GcHandle station_poi{};
  int64_t          station_poi_id = 0;

  bool Matches(FleetTarget current) const
  { return current.object && target.Get() == current.object && target_id == current.id; }
};
// Retired on the game thread. Static destruction must not free managed roots after runtime shutdown.
auto& pending_replay = *new std::optional<DeferredFleetPress>;

FleetTarget BattleTarget(BattleTargetData* context)
{
  const auto id = context ? context->TryCall<"get_TargetID", int64_t>() : il2cpp::CallResult<int64_t>{};
  return id && id.value > 0 ? FleetTarget{context, id.value} : FleetTarget{};
}

FleetTarget MapTarget(PreScanTargetWidget* viewer, bool require_active)
{
  namespace binding = mining_preview_binding;
  auto*      poi    = binding::QueuePoi(viewer, require_active);
  const auto id     = poi ? binding::Read<int64_t>(poi, binding::Native().id) : 0;
  return {poi, id};
}

// A reused card can still have the previous station's buttons. Match the displayed
// battle data and the selected player on both frames, even if the POI has no numeric ID.
FleetTarget StationSelection(PreScanTargetWidget* viewer, BattleTargetData* target)
{
  namespace binding  = mining_preview_binding;
  const auto& fields = binding::Native();
  auto*       user   = base_card_binding::Native().user;
  if (!fields.battle || !user || !target)
    return {};
  const auto owner  = target->TryCall<"get_TargetUserID", Il2CppString*>();
  auto       player = il2cpp::GcHandle::Strong(owner ? reinterpret_cast<Il2CppObject*>(owner.value) : nullptr);
  if (!player)
    return {};
  const auto poi = MapTarget(viewer, true);
  if (!poi.object || binding::Read<BattleTargetData*>(viewer, fields.battle) != target)
    return {};
  auto* context = binding::Read<NavigationInteractionUIContext*>(viewer, fields.context);
  return context && base_card_binding::SameUser(binding::Read<Il2CppObject*>(context, user), player.Get())
             ? poi
             : FleetTarget{};
}

FleetTarget QueueTarget(PreScanTargetWidget* viewer, bool require_active)
{
  const auto poi = MapTarget(viewer, require_active);
  return poi.id != 0 && poi.id != -1 ? poi : FleetTarget{};
}

void RetireFleetReplay()
{
  if (!pending_replay)
    return;
  const auto now = unity::Time::frameCount();
  if (now < pending_replay->frame || static_cast<int64_t>(now) > static_cast<int64_t>(pending_replay->frame) + 1)
    pending_replay.reset();
}

bool ControllerShown(VisibilityController* controller)
{ return controller && controller->IsShown(); }

template <typename T> bool TargetShown(T* widget, const FleetPress& pressed)
{
  if (!widget || !ControllerShown(widget->visibilityController()))
    return false;
  if (!pressed.primary || !Config::Get().control.primary_requires_visible_target)
    return true;
  auto* parent = widget->Parent();
  return parent && parent->IsShowing();
}

// The cards that show a target or a place in space.
template <typename... Viewers> struct ViewerList {
  static bool AnyShown()
  { return (std::ranges::any_of(unity::Instances<Viewers>(), Shown<Viewers>) || ...); }

  static bool OnlyShown(ObjectViewerBaseWidget* original)
  {
    bool found = false;
    auto other = [&](ObjectViewerBaseWidget* widget) {
      if (!Shown(widget))
        return false;
      if (widget != original || found)
        return true;
      found = true;
      return false;
    };
    return !(std::ranges::any_of(unity::Instances<Viewers>(), other) || ...) && found;
  }

  // Hides the shown viewers of the first type that has any.
  static bool HideFirst()
  { return (Hide<Viewers>() || ...); }

private:
  template <typename T> static bool Shown(T* widget)
  { return ControllerShown(widget->visibilityController()); }

  template <typename T> static bool Hide()
  {
    bool hid = false;
    for (auto* widget : unity::Instances<T>())
      if (Shown(widget)) {
        widget->HideAllViewers();
        hid = true;
      }
    return hid;
  }
};

using TargetViewers = ViewerList<AllianceStarbaseObjectViewerWidget, ArmadaObjectViewerWidget,
                                 CelestialObjectViewerWidget, EmbassyObjectViewer, HousingObjectViewerWidget,
                                 MiningObjectViewerWidget, MissionsObjectViewerWidget, PreScanTargetWidget>;

HullType TargetHullType(BattleTargetData* context)
{
  auto* deployed = context ? context->TargetFleetDeployedData() : nullptr;
  auto* hull     = deployed ? deployed->Hull() : nullptr;
  return hull ? hull->Type() : HullType::Any;
}

// A viewer without a visibility controller counts as visible.
bool ArmadaViewerShown(ArmadaObjectViewerWidget* armada)
{
  if (!armada)
    return false;
  if (auto* controller = armada->visibilityController()) {
    const auto state = controller->State();
    return state == VisibilityState::Visible || state == VisibilityState::Show;
  }
  static bool reported = false;
  if (!std::exchange(reported, true))
    spdlog::warn("[Hotkeys] the armada viewer has no visibility controller; treating it as shown");
  return true;
}

// A hidden Wave card must not redirect a target press, but it no longer owns Cancel Warp.
enum class WaveInput { None, Hidden, Consumed };

WaveInput HandleWaveDefense(NavigationInteractionUIViewController* navigation, bool press)
{
  if (auto* join = navigation->WaveDefenseJoin()) {
    if (press)
      join->Press();
    return WaveInput::Consumed;
  }
  // Both Wave cards use the navigation loader. A pooled card can remain visible after selection changes.
  namespace binding = mining_preview_binding;
  auto* loader      = binding::Loader::Of(navigation);
  auto* active      = loader ? loader->activeViewer() : nullptr;
  auto* viewer      = active ? active->As<WaveDefenseObjectViewerWidget>() : nullptr;
  if (!viewer)
    return WaveInput::None;

  if (!unity::Alive(viewer) || !viewer->isActiveAndEnabled())
    return WaveInput::Hidden;
  auto* parent = ControllerShown(viewer->visibilityController()) ? viewer->Parent() : nullptr;
  if (!parent || !parent->IsShowing())
    return WaveInput::Hidden;
  if (!press)
    return WaveInput::Consumed;
  auto*       poi     = loader->activePOI();
  const auto  current = navigation->TryContext();
  const auto& api     = binding::Native();
  if (current && current.value && api.context && api.poi && unity::Alive(poi)
      && binding::Read<NavigationInteractionUIContext*>(viewer, api.context) == current.value
      && binding::Read<binding::Poi*>(current.value, api.poi) == poi && binding::Loader::Of(navigation) == loader
      && loader->activeViewer() == viewer && loader->activePOI() == poi)
    viewer->PressPrimaryButton();
  return WaveInput::Consumed;
}

WaveInput HandleWaveDefense(bool press)
{
  if (auto* controller = unity::Only<NavigationInteractionUIViewController>())
    return HandleWaveDefense(controller, press);

  // The manager also resolves the owner during map changes or if the controller hook was unavailable.
  auto* section = NavigationSectionManager::Instance();
  auto* manager = section ? section->NavigationManager() : nullptr;
  if (manager) {
    const auto current = manager->TryInteractionController();
    if (current && unity::Alive(current.value))
      return HandleWaveDefense(current.value, press);
  }
  // Never click a guessed controller. Any visible card or Join takes precedence over hidden cards.
  auto result = WaveInput::None;
  for (auto* nav : unity::Instances<NavigationInteractionUIViewController>()) {
    const auto wave = HandleWaveDefense(nav, false);
    if (wave == WaveInput::Consumed)
      return wave;
    if (wave == WaveInput::Hidden)
      result = wave;
  }
  return result;
}

bool OnlyFleetTarget(PreScanTargetWidget* viewer)
{
  return TargetViewers::OnlyShown(viewer) && !ViewerList<StarNodeObjectViewerWidget>::AnyShown()
         && !ArmadaViewerShown(unity::Newest<ArmadaObjectViewerWidget>());
}

void DeferFleetPress(DeferredAction action, FleetPlayerData* fleet, PreScanTargetWidget* viewer, FleetTarget target)
{
  pending_replay.reset();
  const auto frame = unity::Time::frameCount();
  if (frame < 0 || !fleet || !viewer || !target.object || !OnlyFleetTarget(viewer))
    return;
  const auto fleet_id = fleet->TryCall<"get_Id", int64_t>();
  if (!fleet_id || fleet_id.value <= 0)
    return;
  DeferredFleetPress request{action,
                             frame,
                             fleet_id.value,
                             target.id,
                             il2cpp::GcHandle::Strong(fleet),
                             il2cpp::GcHandle::Strong(viewer),
                             il2cpp::GcHandle::Strong(target.object)};
  if (action == DeferredAction::EngageStation) {
    // A station's POI need not have a queueable ID. Retain the selection as well as the battle target.
    const auto poi = StationSelection(viewer, request.target.Get<BattleTargetData>());
    if (!poi.object)
      return;
    request.station_poi    = il2cpp::GcHandle::Strong(poi.object);
    request.station_poi_id = poi.id;
    if (!request.station_poi)
      return;
  }
  if (request.fleet && request.viewer && request.target)
    pending_replay = std::move(request);
}

// Requests `type` in one of `states`. If that did not succeed, a fleet already in `help_state` asks for alliance
// help. Preserve the frozen short circuit: successful normal actions do not also submit a help action.
bool RequestFleetAction(FleetLocalViewController* panel, FleetPlayerData* fleet, ActionType type,
                        std::span<const FleetState> states, FleetState help_state = FleetState::Unknown)
{
  bool requested = false;
  if (std::ranges::contains(states, fleet->CurrentState())) {
    if (type != ActionType::Recall || !base_card::KeepOpenForRecall(fleet->Id()))
      NavigationSectionManager::HideInteraction();
    requested = panel->RequestAction(fleet, type, 0, ActionBehaviour::Default);
  }
  if (help_state != FleetState::Unknown && (requested || fleet->CurrentState() == help_state))
    requested = requested || panel->RequestAction(fleet, type, 0, ActionBehaviour::AskHelp);
  spdlog::trace("[Hotkeys] action {} on fleet {} in state {}: {}", type.flagValue, fleet->Id(),
                std::to_underlying(fleet->CurrentState()), requested);
  return requested;
}

// Frame work may open the speedup popup or take a free finish. Only a fresh Repair press may spend tokens.
using RepairShortcutClock = std::chrono::steady_clock;
struct PendingRepairShortcut {
  il2cpp::GcHandle                fleet;
  int64_t                         id;
  RepairShortcutClock::time_point deadline;
};

auto&    pending_repair_shortcut    = *new std::optional<PendingRepairShortcut>;
uint64_t repair_shortcut_generation = 0;
// Unity caches a key-down across all updates in its input frame, even if the popup changes.
int32_t                         repair_down_frame     = -1;
constexpr auto                  kRepairShortcutWindow = std::chrono::seconds(6);
constexpr auto                  kFreeRepairPoll       = std::chrono::milliseconds(500);
RepairShortcutClock::time_point next_free_repair_check;
// A job can outlive a selection change or be rebound to a new managed object during a sync.
std::unordered_map<int64_t, int32_t> free_repair_requests;

// Observe the same Repairing -> Docked transition as fleet notifications. Reuse the selection
// poll, without retaining game objects, retrying the action or treating a return as server success.
struct FreeRepairObservation {
  int64_t                         fleet_id;
  RepairShortcutClock::time_point sent;
};
std::optional<FreeRepairObservation> free_repair_observation;

void ObserveFreeRepair(int64_t id, FleetState state, RepairShortcutClock::time_point now)
{
  if (!free_repair_observation)
    return;
  const auto elapsed = now - free_repair_observation->sent;
  if (id == free_repair_observation->fleet_id && elapsed <= std::chrono::seconds(10)) {
    if (state == FleetState::Repairing)
      return;
    if (state == FleetState::Docked) {
      spdlog::info("[FreeRepair] Selected ship observed Docked after {} ms",
                   std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count());
      free_repair_observation.reset();
      return;
    }
  }
  spdlog::info("[FreeRepair] Observation ended without confirming Docked");
  free_repair_observation.reset();
}

void ResetRepairShortcut()
{
  ++repair_shortcut_generation;
  pending_repair_shortcut.reset();
}

bool RepairSpeedupsEnabled()
{
  const auto& control = Config::Get().control;
  return control.repair_speedups && control.hotkeys_enabled && !control.use_scopely_hotkeys;
}

void BeginRepairShortcut(FleetPlayerData* fleet)
{
  ResetRepairShortcut();
  if (!RepairSpeedupsEnabled())
    return;
  const auto id   = fleet->TryId();
  auto       root = il2cpp::GcHandle::Weak(fleet);
  const auto now  = RepairShortcutClock::now();
  if (id && id.value > 0 && root)
    pending_repair_shortcut.emplace(PendingRepairShortcut{std::move(root), id.value, now + kRepairShortcutWindow});
}

// The popup owns Repair before the shared Recall binding or a request for alliance help.
bool HandleRepairPopup()
{
  const auto frame = unity::Time::frameCount();
  if (frame >= 0 && frame == repair_down_frame)
    return true;
  repair_down_frame = frame;
  if (Hub::IsInChat())
    return false;
  // Without popup tracking, check canvas ownership only. Never authorize a press without a tracked repair.
  auto*      panel    = InventoryPopupTrackingAvailable() ? FleetBarViewController::NewestPanel() : nullptr;
  auto       fleet    = il2cpp::GcHandle::Strong(panel ? panel->fleet() : nullptr);
  auto*      selected = fleet.Get<FleetPlayerData>();
  const auto focus    = unity::Key::TryIsInputFocused();
  const bool apply    = selected && frame >= 0 && focus && !focus.value && unity::Application::isFocused()
                        && selected->CurrentState() == FleetState::Repairing;
  const auto popup    = PressRepairSpeedup(selected, apply, !Shortcut::IsDown(Action::kActionRepair, false));
  if (popup == SpeedupPress::kAbsent)
    return false;
  // After Smart or Details, observe the resulting quote just like a mouse click. Never
  // reopen the paid speedup flow because the server hasn't applied the tokens yet.
  ResetRepairShortcut();
  return true;
}

void AdvanceRepairShortcut(RepairShortcutClock::time_point now = RepairShortcutClock::now())
{
  // A fresh Repair shortcut can request the speedup popup once. A passive check can only
  // finish an already free repair on the currently selected ship, regardless of how it started.
  const bool requested = pending_repair_shortcut.has_value();
  if (!requested && now < next_free_repair_check)
    return;
  next_free_repair_check = now + kFreeRepairPoll;
  if (!RepairSpeedupsEnabled() || Shortcut::CaptureBlocksShortcuts()) {
    free_repair_observation.reset();
    if (requested)
      ResetRepairShortcut();
    return;
  }
  const auto frame = unity::Time::frameCount();
  if (frame >= 0 && frame == repair_down_frame)
    return;
  const auto generation = repair_shortcut_generation;
  const auto focus      = unity::Key::TryIsInputFocused();
  if (frame < 0 || !focus || focus.value || !unity::Application::isFocused() || unity::Input::anyKeyDown()
      || Shortcut::IsDown(Action::kActionRepair) || Hub::IsInChat()) {
    if (requested && generation == repair_shortcut_generation)
      ResetRepairShortcut();
    return;
  }
  auto*      panel    = FleetBarViewController::NewestPanel();
  auto       fleet    = panel ? il2cpp::GcHandle::Strong(panel->fleet()) : il2cpp::GcHandle{};
  auto*      selected = fleet.Get<FleetPlayerData>();
  const auto id       = selected ? selected->TryId() : il2cpp::CallResult<int64_t>{};
  if (generation != repair_shortcut_generation)
    return;
  if (!id || id.value <= 0
      || (requested
          && (now >= pending_repair_shortcut->deadline || id.value != pending_repair_shortcut->id
              || selected != pending_repair_shortcut->fleet.Get()))) {
    free_repair_observation.reset();
    if (requested)
      ResetRepairShortcut();
    return;
  }
  const auto state = selected->CurrentState();
  if (generation != repair_shortcut_generation)
    return;
  ObserveFreeRepair(id.value, state, now);
  if (state != FleetState::Repairing)
    return;
  if (requested)
    pending_repair_shortcut.reset();

  const auto active = IJob::ForRepair(selected);
  auto       root   = active ? il2cpp::GcHandle::Strong(active.value) : il2cpp::GcHandle{};
  auto*      job    = root ? root.Get<il2cpp::Object>()->As<RepairJob>() : nullptr;
  if (!job)
    return;
  const auto job_id = job->TryId();
  if (!job_id || job_id.value == 0)
    return;
  const auto last = free_repair_requests.find(id.value);
  // Never retry on a timer. Once the observation ends, a fresh Repair press can recover
  // a job that the game left running after a failed request.
  if (last != free_repair_requests.end() && last->second == job_id.value && (!requested || free_repair_observation))
    return;
  free_repair_observation.reset();

  // Job implements ITimerData. Resolve its TimeSpan on the runtime class.
  const auto        remaining    = root.Get<TimerDataContext>()->TryRemainingTime();
  constexpr int64_t five_minutes = 300LL * 10'000'000; // System.TimeSpan ticks
  const bool        in_window    = remaining && remaining.value.ticks > 0 && remaining.value.ticks < five_minutes;
  if (!requested && !in_window)
    return;
  const auto arena = selected->TryIsInArena();
  if (!arena || arena.value)
    return;

  const bool free = in_window && job->OffersFreeFinish();
  if (!free && !requested)
    return;
  if (free
      && (!unity::Input::MouseButtonStateAvailable() || unity::Input::GetMouseButton(0)
          || unity::Input::GetMouseButtonUp(0)))
    return;
  const auto surface = InspectRepairSurface(selected, job);
  if (surface == RepairSurface::kBlocked || (!free && surface != RepairSurface::kPanel))
    return;

  // UI and quote reads can rebind a panel. Never transfer a free quote to another ship or job.
  auto*      manager    = FleetsManager::Instance();
  const auto current    = IJob::ForRepair(selected);
  const auto current_id = selected->TryId();
  if (!manager || !current || current.value != job || !current_id || current_id.value != id.value
      || selected->CurrentState() != FleetState::Repairing || panel != FleetBarViewController::NewestPanel()
      || panel->fleet() != selected || generation != repair_shortcut_generation || !RepairSpeedupsEnabled())
    return;

  // Keep RequestConfirmation even when the quote is zero. If it changes, native UI still owns spending.
  if (free) {
    free_repair_requests[id.value] = job_id.value;
    free_repair_observation        = FreeRepairObservation{id.value, now};
  }
  const auto result = manager->TryRequestRepairSpeedup(selected);
  // Client 283 returns false even after forwarding the action. Only report the managed call.
  if (free)
    spdlog::info("[FreeRepair] Selected repair at {}s, zero cost, source={}, request call {}",
                 remaining.value.ticks / 10'000'000, surface == RepairSurface::kPopup ? "popup" : "panel",
                 result ? "returned" : "failed");
}

bool FleetReplaySourceMatches(const DeferredFleetPress& request, FleetPlayerData* fleet, PreScanTargetWidget* viewer)
{
  auto* panel = FleetBarViewController::NewestPanel();
  if (!panel || panel->fleet() != fleet || request.fleet.Get() != fleet)
    return false;
  const auto fleet_id = fleet->TryCall<"get_Id", int64_t>();
  const auto alive    = unity::TryAlive(viewer);
  return fleet_id && fleet_id.value == request.fleet_id && alive && alive.value && request.viewer.Get() == viewer
         && OnlyFleetTarget(viewer);
}

// A station can remain hull-less permanently. Only positive station evidence can distinguish it
// from a ship whose Add button has not bound yet. Recheck on replay before native Engage.
bool StationWithoutAdd(PreScanTargetWidget* viewer, BattleTargetData* context)
{
  if (!context)
    return false;
  const auto station = context->TryCall<"get_IsStarbase", bool>();
  if (!station || !station.value)
    return false;
  const auto own   = context->TryCall<"get_IsOwnStation", bool>();
  const auto valid = context->TryCall<"get_IsValid", bool>();
  return own && !own.value && valid && valid.value && viewer->HasInactiveOrMissingAddButton();
}

bool TryQueueTarget(PreScanTargetWidget* viewer, FleetPlayerData* fleet, ActionQueueManager* queue, bool primary,
                    const DeferredFleetPress* replay)
{
  const auto unlocked = queue->TryIsQueueUnlocked();
  if (!unlocked)
    return true;
  if (!unlocked.value)
    return false;
  auto*      buttons = viewer->scanEngageButtonsWidget();
  auto*      context = buttons ? buttons->Context() : nullptr;
  const auto type    = TargetHullType(context);
  if (!replay && type == HullType::Any) {
    if (primary && StationWithoutAdd(viewer, context) && buttons->enabled()) {
      DeferFleetPress(DeferredAction::EngageStation, fleet, viewer, BattleTarget(context));
      return true;
    }
    // Fresh Primary already checked Wave Defense. Add alone must not arm behind a popup either.
    if (primary || HandleWaveDefense(false) == WaveInput::None)
      DeferFleetPress(DeferredAction::Add, fleet, viewer, QueueTarget(viewer, false));
    return true;
  }
  auto* add = viewer->addToQueueButtonWidget();
  if (type == HullType::ArmadaTarget || !add || !add->isActiveAndEnabled())
    return false;
  auto*      listener = add->semaphoreButtonListener();
  const auto full     = listener ? queue->TryIsQueueFull(fleet) : il2cpp::CallResult<bool>{};
  if (!full || full.value)
    return true;
  if (replay
      && (!FleetReplaySourceMatches(*replay, fleet, viewer) || !replay->Matches(QueueTarget(viewer, true))
          || viewer->addToQueueButtonWidget() != add || add->semaphoreButtonListener() != listener))
    return true;
  if (auto* button = listener->button()) {
    button->Press();
    TargetViewers::HideFirst();
  }
  return true;
}

// Acts on a shown pre-scan card. Returns true when the press was used, including when it was deferred to the next
// frame.
bool ActOnPreScan(PreScanTargetWidget* pre_scan, const FleetPress& pressed, FleetPlayerData* fleet,
                  ActionQueueManager* queue, const DeferredFleetPress* replay = nullptr)
{
  auto* buttons = pre_scan->scanEngageButtonsWidget();

  // A mining node's card sits on top of the pre-scan: scan it or start mining.
  if (auto* mine = unity::Newest<MiningObjectViewerWidget>(); TargetShown(mine, pressed)) {
    if (replay)
      return true; // A saved pre-scan action cannot transfer to an overlapping mining card.
    if (pressed.secondary && buttons) {
      buttons->OnScanButtonClicked();
      return true;
    }
    if (pressed.primary) {
      mine->MineClicked();
      return true;
    }
  }

  if (pressed.queue && (TryQueueTarget(pre_scan, fleet, queue, pressed.primary, replay) || replay))
    return true;

  if (pressed.secondary && buttons) {
    buttons->OnScanButtonClicked();
    return true;
  }

  if (pressed.primary && buttons && buttons->enabled()) {
    auto*      context = buttons->Context();
    const auto type    = TargetHullType(context);
    const bool station = replay && replay->action == DeferredAction::EngageStation;
    if (station && (type != HullType::Any || !StationWithoutAdd(pre_scan, context)))
      return true;
    if (replay
        && (!FleetReplaySourceMatches(*replay, fleet, pre_scan) || pre_scan->scanEngageButtonsWidget() != buttons
            || buttons->Context() != context || !replay->Matches(BattleTarget(context))))
      return true;
    if (station) {
      const auto poi = StationSelection(pre_scan, context);
      if (!poi.object || poi.object != replay->station_poi.Get() || poi.id != replay->station_poi_id)
        return true;
    }
    // An armada target whose armada card is already open is joined from that card instead.
    const bool joins_from_card =
        type == HullType::ArmadaTarget && ArmadaViewerShown(unity::Newest<ArmadaObjectViewerWidget>());
    if (!joins_from_card && (type != HullType::Any || replay)) {
      if (type != HullType::ArmadaTarget) {
        buttons->OnEngageButtonClicked();
      } else if (auto* attack = pre_scan->armadaAttackButton(); attack && attack->isActiveAndEnabled()) {
        if (auto* button = attack->UnityButton())
          button->Press();
      } else {
        buttons->OnArmadaButtonClicked();
      }
      return true;
    }
    if (type == HullType::Any) {
      DeferFleetPress(DeferredAction::Engage, fleet, pre_scan, BattleTarget(context));
      return true;
    }
  }
  return false;
}

template <class T> std::optional<T> WarpObservation(const il2cpp::CallResult<T>& value)
{ return value ? std::optional{value.value} : std::nullopt; }
template <class T> il2cpp::GcHandle WarpRoot(const il2cpp::CallResult<T*>& value)
{
  if (!value || !value.value)
    return {};
  auto root = il2cpp::GcHandle::Strong(value.value);
  if (!root || !root.Get() || !root.template Get<il2cpp::Object>()->template Is<T>())
    return {};
  return root;
}
template <class T> il2cpp::GcHandle WarpRoot(T* value)
{ return WarpRoot(il2cpp::CallResult<T*>{true, value}); }
planned_system_warp::Vec3 WarpPosition(unity::Vector3 position)
{ return {position.x, position.y, position.z}; }
std::uintptr_t WarpIdentity(const il2cpp::GcHandle& root)
{ return reinterpret_cast<std::uintptr_t>(root.Get()); }

// --- Discovery towing ---

namespace tow_native = discovery_tow_binding;
using TowClock       = std::chrono::steady_clock;
struct DiscoveryTowRun {
  discovery_tow::Request request;
  il2cpp::GcHandle       owner, selected, discovery, destination, baseline, iterator, coroutine, callbacks;
  TowClock::time_point   next_poll{};
  bool                   starting = true;
};
struct DiscoveryTowState {
  std::uint64_t                    generation = 0;
  std::shared_ptr<DiscoveryTowRun> run;
  bool                             updating = false;
};
DiscoveryTowState& DiscoveryTowing()
{
  // Pending roots are released by the game-thread cancel/finish path, never by
  // a static destructor calling IL2CPP after runtime shutdown.
  static auto* state = new DiscoveryTowState;
  return *state;
}
std::int64_t TowMilliseconds()
{ return std::chrono::duration_cast<std::chrono::milliseconds>(TowClock::now().time_since_epoch()).count(); }
bool TowInputMode()
{
  const auto& config = Config::Get();
  return config.control.hotkeys_enabled && !config.control.use_scopely_hotkeys && !Shortcut::CaptureBlocksShortcuts();
}
bool TowOwnerAlive(DeploymentManager* owner)
{
  if (!owner || !owner->Is<unity::UnityObject>())
    return false;
  const auto alive = unity::TryAlive(owner);
  return alive && alive.value;
}
bool TowCurrent(const std::shared_ptr<DiscoveryTowRun>& run)
{ return run && DiscoveryTowing().run == run && DiscoveryTowing().generation == run->request.generation; }
void StopDiscoveryTow(const std::shared_ptr<DiscoveryTowRun>& run)
{
  if (run && TowOwnerAlive(run->owner.Get<DeploymentManager>())) {
    // The iterator overload also retires a StartCoroutine that changed native
    // state and then failed without returning a Coroutine handle.
    if (!tow_native::Stop(run->owner.Get<DeploymentManager>(), run->iterator.Get<tow_native::Routine>(),
                          run->coroutine.Get<tow_native::Coroutine>()))
      spdlog::warn("[Hotkeys] Discovery course stop unconfirmed; tow submission retired");
  }
}
void CancelDiscoveryTow()
{
  auto& state = DiscoveryTowing();
  ++state.generation;
  auto old = std::exchange(state.run, {}); // StopCoroutine may reenter; it never owns the replacement request.
  StopDiscoveryTow(old);
}
struct DiscoveryTowObservation {
  discovery_tow::Evidence evidence;
  il2cpp::GcHandle        course;
};
discovery_tow::Evidence ObserveDiscoveryTowSource(const std::shared_ptr<DiscoveryTowRun>& run)
{
  discovery_tow::Evidence e;
  e.generation  = DiscoveryTowing().generation;
  e.now_ms      = TowMilliseconds();
  e.input_mode  = TowInputMode();
  auto* owner   = run->owner.Get<DeploymentManager>();
  e.owner_alive = TowOwnerAlive(owner);
  if (!e.owner_alive)
    return e;
  auto current_owner =
      WarpRoot(planned_warp_binding::StaticReference<"get_Instance", DeploymentManager, DeploymentManager>());
  auto fleets   = WarpRoot(planned_warp_binding::StaticReference<"get_Instance", FleetsManager, FleetsManager>());
  auto sections = WarpRoot(
      planned_warp_binding::StaticReference<"get_Instance", NavigationSectionManager, NavigationSectionManager>());
  if (!current_owner || !fleets || !sections)
    return e;
  e.owner            = WarpIdentity(current_owner);
  const auto section = sections.Get<NavigationSectionManager>()->TryCall<"get_CurrentSection", SectionID>();
  if (section)
    e.section = std::to_underlying(section.value);
  auto selected  = WarpRoot(fleets.Get<FleetsManager>()->TryCall<"GetFleetPlayerData", FleetPlayerData*(int32_t)>(
      run->request.selected_index));
  auto discovery = WarpRoot(fleets.Get<FleetsManager>()->TryCall<"GetFleetPlayerData", FleetPlayerData*(int32_t)>(
      run->request.discovery_index));
  if (!selected || !discovery || current_owner.Get() != run->owner.Get())
    return e;
  e.selected_object  = WarpIdentity(selected);
  e.discovery_object = WarpIdentity(discovery);
  e.selected         = WarpObservation(selected.Get<FleetPlayerData>()->TryId());
  e.discovery        = WarpObservation(discovery.Get<FleetPlayerData>()->TryId());
  auto address       = WarpRoot(discovery.Get<FleetPlayerData>()->TryAddress());
  if (address)
    e.destination_matches = WarpObservation(
        run->destination.Get<NodeAddress>()->TryCall<"Equals", bool(NodeAddress*)>(address.Get<NodeAddress>()));
  e.can_tow      = WarpObservation(owner->TryCall<"CanTow", bool(FleetPlayerData*)>(discovery.Get<FleetPlayerData>()));
  e.can_be_towed = WarpObservation(owner->TryCall<"CanBeTowed", bool(FleetPlayerData*, FleetPlayerData*)>(
      selected.Get<FleetPlayerData>(), discovery.Get<FleetPlayerData>()));
  e.generation   = DiscoveryTowing().generation;
  e.input_mode   = TowInputMode();
  e.now_ms       = TowMilliseconds();
  return e;
}
DiscoveryTowObservation ObserveDiscoveryTow(const std::shared_ptr<DiscoveryTowRun>& run,
                                            const discovery_tow::Request&           expected)
{
  DiscoveryTowObservation result;
  auto&                   e = result.evidence;
  e                         = ObserveDiscoveryTowSource(run);
  auto* owner               = run->owner.Get<DeploymentManager>();
  // The final recheck passes its new retirement ticket explicitly. Do not query
  // a course on an unavailable/replaced source merely to reject it afterward.
  if (!owner || !discovery_tow::SourceMatches(expected, e))
    return result;
  const auto state = tow_native::State(run->iterator.Get<tow_native::Routine>());
  e.iterator_state = WarpObservation(state);
  if (!state || state.value != -1)
    return result;
  const auto course = owner->TryPlannedCourse(run->request.selected);
  if (!course)
    return result;
  if (!course.value) {
    e.course = 0; // Successful null is distinct from unavailable observation.
    return result;
  }
  result.course = WarpRoot(course);
  if (!result.course)
    return result;
  e.course            = WarpIdentity(result.course);
  e.course_fleet      = WarpObservation(result.course.Get<CourseData>()->TryFleetId());
  e.course_in_use     = WarpObservation(result.course.Get<CourseData>()->TryInUse());
  auto path           = WarpRoot(result.course.Get<CourseData>()->TryPath());
  auto target         = WarpRoot(result.course.Get<CourseData>()->TryTarget());
  auto target_address = target ? WarpRoot(target.Get<CourseNode>()->TryAddress()) : il2cpp::GcHandle{};
  if (path)
    e.course_valid = WarpObservation(path.Get<PathFinderResultData>()->TryCall<"get_Valid", bool>());
  if (target_address)
    e.course_destination_matches = WarpObservation(
        run->destination.Get<NodeAddress>()->TryCall<"Equals", bool(NodeAddress*)>(target_address.Get<NodeAddress>()));
  e.generation = DiscoveryTowing().generation; // Every managed call above can reenter cancellation.
  return result;
}
DiscoveryTowObservation ObserveDiscoveryTow(const std::shared_ptr<DiscoveryTowRun>& run)
{ return ObserveDiscoveryTow(run, run->request); }
void DiscoveryTowFrame()
{
  auto&      state = DiscoveryTowing();
  const auto run   = state.run;
  if (!run || state.updating)
    return;
  if (!TowInputMode()) {
    CancelDiscoveryTow();
    return;
  }
  if (TowMilliseconds() >= run->request.deadline_ms) {
    CancelDiscoveryTow();
    return;
  }
  if (run->starting || TowClock::now() < run->next_poll)
    return;
  state.updating = true;
  struct Updating {
    bool& active;
    ~Updating()
    { active = false; }
  } updating{state.updating};
  run->next_poll      = TowClock::now() + std::chrono::milliseconds(50);
  const auto observed = ObserveDiscoveryTow(run);
  if (!TowCurrent(run))
    return;
  const auto decision = discovery_tow::Evaluate(run->request, observed.evidence);
  if (decision == discovery_tow::Decision::Wait)
    return;
  if (decision == discovery_tow::Decision::Cancel) {
    CancelDiscoveryTow();
    return;
  }
  // Retire BEFORE StopCoroutine or submitting: both can reenter. A replacement
  // request wins, and this exact operation can submit at most once.
  state.run.reset();
  const auto ticket = ++state.generation;
  StopDiscoveryTow(run);
  if (state.generation != ticket || state.run)
    return;
  auto completed       = run->request;
  completed.generation = ticket;
  const auto current   = ObserveDiscoveryTow(run, completed);
  if (state.generation != ticket || state.run || !TowInputMode() || !TowOwnerAlive(run->owner.Get<DeploymentManager>())
      || current.course.Get() != observed.course.Get()
      || discovery_tow::Evaluate(completed, current.evidence) != discovery_tow::Decision::Submit)
    return;
  // Course getters above can synchronously change section/input/source without
  // cancelling the request. Refresh those identities at the command boundary.
  const auto source = ObserveDiscoveryTowSource(run);
  if (state.generation != ticket || state.run || !discovery_tow::SourceMatches(completed, source))
    return;
  const auto submitted = tow_native::Submit(run->owner.Get<DeploymentManager>(), completed.selected,
                                            completed.discovery, run->callbacks.Get<tow_native::Reference>());
  spdlog::info("[Hotkeys] Discovery tow for fleet {}: {}", completed.selected,
               submitted ? "request submitted" : "request unavailable");
}
bool BeginDiscoveryTow(FleetBarViewController* bar, int32_t index)
{
  auto&      state  = DiscoveryTowing();
  const auto ticket = ++state.generation;
  auto       old    = std::exchange(state.run, {});
  StopDiscoveryTow(old);
  if (state.generation != ticket || !TowInputMode() || !tow_native::Native().ready)
    return false;
  auto owner  = WarpRoot(planned_warp_binding::StaticReference<"get_Instance", DeploymentManager, DeploymentManager>());
  auto fleets = WarpRoot(planned_warp_binding::StaticReference<"get_Instance", FleetsManager, FleetsManager>());
  auto sections = WarpRoot(
      planned_warp_binding::StaticReference<"get_Instance", NavigationSectionManager, NavigationSectionManager>());
  auto context = WarpRoot(bar->TryCall<"get_CanvasContext", FleetBarContext*>());
  if (!owner || !fleets || !sections || !context || !TowOwnerAlive(owner.Get<DeploymentManager>()))
    return false;
  auto selected =
      WarpRoot(fleets.Get<FleetsManager>()->TryCall<"GetFleetPlayerData", FleetPlayerData*(int32_t)>(index));
  auto data = WarpRoot(context.template Get<FleetBarContext>()->TryCall<"get_FleetData", il2cpp::ArrayObject*>());
  if (!selected || !data)
    return false;
  const auto array = il2cpp::TryReferenceArray<FleetPlayerData*>(data.Get());
  if (!array || !array.value)
    return false;
  il2cpp::GcHandle discovery;
  int32_t          discovery_slot = -1;
  for (auto* candidate : il2cpp::Items(array.value)) {
    auto root = WarpRoot(candidate);
    if (!candidate)
      continue;
    if (!root)
      return false;
    const auto hull = planned_warp_binding::Scalar<"get_HullId", int64_t>(root.template Get<FleetPlayerData>());
    const auto slot = planned_warp_binding::Scalar<"get_Index", int32_t>(root.template Get<FleetPlayerData>());
    if (!hull || !slot)
      return false;
    if (hull.value == 1307832955 && slot.value >= 0 && (discovery_slot < 0 || slot.value < discovery_slot)) {
      discovery      = std::move(root);
      discovery_slot = slot.value;
    }
  }
  if (!discovery)
    return false;
  const auto selected_id     = selected.Get<FleetPlayerData>()->TryId();
  const auto discovery_id    = discovery.Get<FleetPlayerData>()->TryId();
  const auto discovery_index = planned_warp_binding::Scalar<"get_Index", int32_t>(discovery.Get<FleetPlayerData>());
  const auto section         = sections.Get<NavigationSectionManager>()->TryCall<"get_CurrentSection", SectionID>();
  auto       address         = WarpRoot(discovery.Get<FleetPlayerData>()->TryAddress());
  auto       destination =
      address ? WarpRoot(address.Get<NodeAddress>()->TryCall<"Clone", NodeAddress*>()) : il2cpp::GcHandle{};
  if (!selected_id || !discovery_id || !discovery_index || !section || !destination || selected_id.value <= 0
      || discovery_id.value <= 0 || selected_id.value == discovery_id.value || discovery_index.value != discovery_slot
      || discovery_index.value == index)
    return false;
  const auto can_tow =
      owner.Get<DeploymentManager>()->TryCall<"CanTow", bool(FleetPlayerData*)>(discovery.Get<FleetPlayerData>());
  const auto can_be_towed =
      owner.Get<DeploymentManager>()->TryCall<"CanBeTowed", bool(FleetPlayerData*, FleetPlayerData*)>(
          selected.Get<FleetPlayerData>(), discovery.Get<FleetPlayerData>());
  if (!can_tow || !can_tow.value || !can_be_towed || !can_be_towed.value)
    return false;
  auto run            = std::make_shared<DiscoveryTowRun>();
  run->callbacks      = tow_native::Callbacks(); // Construct/read back real delegates before native work starts.
  const auto baseline = owner.Get<DeploymentManager>()->TryPlannedCourse(selected_id.value);
  if (!run->callbacks || !baseline)
    return false;
  run->baseline = WarpRoot(baseline);
  if (baseline.value && !run->baseline)
    return false;
  run->owner       = std::move(owner);
  run->selected    = std::move(selected);
  run->discovery   = std::move(discovery);
  run->destination = std::move(destination);
  run->request     = {.generation       = ticket,
                      .selected         = selected_id.value,
                      .discovery        = discovery_id.value,
                      .selected_index   = index,
                      .discovery_index  = discovery_index.value,
                      .section          = std::to_underlying(section.value),
                      .owner            = WarpIdentity(run->owner),
                      .selected_object  = WarpIdentity(run->selected),
                      .discovery_object = WarpIdentity(run->discovery),
                      .baseline         = WarpIdentity(run->baseline),
                      .deadline_ms      = TowMilliseconds() + 30'000};
  if (state.generation != ticket)
    return false;
  state.run              = run;
  const auto before_plan = ObserveDiscoveryTowSource(run);
  if (!TowCurrent(run) || !discovery_tow::SourceMatches(run->request, before_plan)) {
    if (TowCurrent(run))
      CancelDiscoveryTow();
    return false;
  }
  run->iterator = WarpRoot(tow_native::Plan(run->owner.Get<DeploymentManager>(), run->selected.Get<FleetPlayerData>(),
                                            run->destination.Get<NodeAddress>()));
  if (!TowCurrent(run))
    return false;
  if (!run->iterator
      || !tow_native::FreshIterator(run->iterator.Get<tow_native::Routine>(), run->selected.Get<FleetPlayerData>(),
                                    run->destination.Get<NodeAddress>())) {
    CancelDiscoveryTow();
    return false;
  }
  const auto before_start = ObserveDiscoveryTowSource(run);
  if (!TowCurrent(run) || !discovery_tow::SourceMatches(run->request, before_start)) {
    if (TowCurrent(run))
      CancelDiscoveryTow();
    return false;
  }
  const auto started = tow_native::Start(run->owner.Get<DeploymentManager>(), run->iterator.Get<tow_native::Routine>());
  run->coroutine     = WarpRoot(started);
  if (!TowCurrent(run)) {
    StopDiscoveryTow(run);
    return false;
  }
  if (!started || !run->coroutine) {
    CancelDiscoveryTow();
    return false;
  }
  run->starting = false;
  return true;
}

planned_system_warp::Visibility WarpViewerVisibility(StarNodeObjectViewerWidget* node)
{
  auto source = WarpRoot(node);
  if (!source)
    return planned_system_warp::Visibility::Unavailable;
  auto visibility = WarpRoot(source.Get<StarNodeObjectViewerWidget>()->visibilityController());
  if (!visibility || !VisibilityController::Class::HasField<"_state", VisibilityState>())
    return planned_system_warp::Visibility::Unavailable;
  const auto state = visibility.Get<VisibilityController>()->state();
  if (state != VisibilityState::Visible && state != VisibilityState::Show)
    return state == VisibilityState::Hide || state == VisibilityState::Hidden
               ? planned_system_warp::Visibility::Hidden
               : planned_system_warp::Visibility::Unavailable;
  auto       parent = WarpRoot(planned_warp_binding::Reference<"get_Parent", ParentObjectViewerViewController>(
      source.Get<StarNodeObjectViewerWidget>()));
  const auto showing =
      parent ? planned_warp_binding::Scalar<"get_IsShowing", bool>(parent.Get<ParentObjectViewerViewController>())
             : il2cpp::CallResult<bool>{};
  return !showing        ? planned_system_warp::Visibility::Unavailable
         : showing.value ? planned_system_warp::Visibility::Visible
                         : planned_system_warp::Visibility::Hidden;
}

// Resume only an unused ordinary course that still describes this fleet and the retained galaxy selection.
// Every managed source is operation-local and rooted; all policy observations are copied values.
template <class ReadContext> bool TryPlannedSystemWarp(FleetPlayerData* fleet, ReadContext&& read_context)
{
  try {
    auto fleet_root = WarpRoot(fleet);
    auto context    = WarpRoot(read_context());
    if (!fleet_root || !context || Hub::CurrentSection() != SectionID::Navigation_Galaxy)
      return false;
    const auto fleet_id = fleet_root.template Get<FleetPlayerData>()->TryId();
    if (!fleet_id)
      return false;
    auto deployment =
        WarpRoot(planned_warp_binding::StaticReference<"get_Instance", DeploymentManager, DeploymentManager>());
    auto section = WarpRoot(
        planned_warp_binding::StaticReference<"get_Instance", NavigationSectionManager, NavigationSectionManager>());
    if (!deployment || !section)
      return false;
    auto navigation = WarpRoot(planned_warp_binding::Reference<"get_NavigationManager", NavigationManager>(
        section.Get<NavigationSectionManager>()));
    if (!navigation)
      return false;
    auto controller = WarpRoot(navigation.Get<NavigationManager>()->TryInteractionController());
    if (!controller)
      return false;
    auto helper = WarpRoot(controller.Get<NavigationInteractionUIViewController>()->TryFleetHelper());
    if (!helper)
      return false;
    LocaleTextContext* message      = nullptr;
    const auto         can_navigate = helper.Get<FleetNavigationHelper>()->TryValidateInput(fleet_id.value, message);
    auto               message_root = WarpRoot(message);
    if (!can_navigate || !can_navigate.value || (message && !message_root))
      return false;
    auto course = WarpRoot(deployment.Get<DeploymentManager>()->TryPlannedCourse(fleet_id.value));
    if (!course)
      return false;
    auto path          = WarpRoot(course.Get<CourseData>()->TryPath());
    auto target        = WarpRoot(course.Get<CourseData>()->TryTarget());
    auto start         = WarpRoot(course.Get<CourseData>()->TryStart());
    auto fleet_address = WarpRoot(fleet_root.template Get<FleetPlayerData>()->TryAddress());
    if (!path || !target || !start || !fleet_address)
      return false;
    auto target_address = WarpRoot(target.Get<CourseNode>()->TryAddress());
    auto start_address  = WarpRoot(start.Get<CourseNode>()->TryAddress());
    auto context_path   = WarpRoot(context.template Get<NavigationInteractionUIContext>()->TryPath());
    auto animator       = WarpRoot(navigation.Get<NavigationManager>()->TryTransitionAnimator());
    if (!target_address || !start_address || !context_path || !animator)
      return false;

    planned_system_warp::Evidence evidence{.primary = true, .galaxy = true};
    evidence.selected_fleet_id   = fleet_id.value;
    evidence.course_fleet_id     = WarpObservation(course.Get<CourseData>()->TryFleetId());
    evidence.native_can_navigate = can_navigate.value;
    evidence.course_type         = WarpObservation(course.Get<CourseData>()->TryType());
    evidence.target_action       = WarpObservation(course.Get<CourseData>()->TryTargetAction());
    evidence.in_use              = WarpObservation(course.Get<CourseData>()->TryInUse());
    evidence.is_warp             = WarpObservation(course.Get<CourseData>()->TryWarp());
    evidence.is_recall           = WarpObservation(course.Get<CourseData>()->TryRecall());
    evidence.is_wormhole         = WarpObservation(course.Get<CourseData>()->TryWormhole());
    evidence.has_toll            = WarpObservation(course.Get<CourseData>()->TryToll());
    evidence.path_result         = WarpObservation(path.Get<PathFinderResultData>()->TryResult());
    evidence.target_depth        = WarpObservation(target_address.Get<NodeAddress>()->TryNodeDepth());
    evidence.start_system        = WarpObservation(start_address.Get<NodeAddress>()->TrySystem());
    evidence.start_instance      = WarpObservation(start_address.Get<NodeAddress>()->TryInstance());
    evidence.fleet_system        = WarpObservation(fleet_address.Get<NodeAddress>()->TrySystem());
    evidence.fleet_instance      = WarpObservation(fleet_address.Get<NodeAddress>()->TryInstance());
    evidence.target_node_id      = WarpObservation(target.Get<CourseNode>()->TryId());
    const auto destination       = target.Get<CourseNode>()->TrySystemPosition();
    const auto galaxy_position   = target.Get<CourseNode>()->TryGalaxyPosition();
    const auto retained_position = context.template Get<NavigationInteractionUIContext>()->TryPosition();
    if (destination)
      evidence.system_position = WarpPosition(destination.value);
    if (galaxy_position)
      evidence.target_galaxy_position = WarpPosition(galaxy_position.value);
    if (retained_position) {
      const auto projected = animator.Get<NavigationTransitionAnimator>()->TryWorldToDepth(retained_position.value, 1);
      if (projected)
        evidence.projected_context_position = WarpPosition(projected.value);
    }
    const auto observed_tree = context.template Get<NavigationInteractionUIContext>()->TryTreeNode();
    auto       tree          = WarpRoot(observed_tree);
    if (observed_tree && !observed_tree.value)
      evidence.tree_node = 0;
    else if (tree) {
      evidence.tree_node = WarpIdentity(tree);
      evidence.tree_id   = WarpObservation(tree.template Get<ITreeNode>()->TryId());
      evidence.tree_type = WarpObservation(tree.template Get<ITreeNode>()->TryType());
    }
    evidence.path_identity = {WarpIdentity(path), WarpIdentity(context_path)};

    // Getter/validator calls can reenter game code. Recheck the selected source before dispatch, without keeping
    // any previous result across actions or using a different fleet/context's destination.
    auto current_context = WarpRoot(read_context());
    auto panel           = WarpRoot(FleetBarViewController::NewestPanel());
    auto current_fleet   = panel ? WarpRoot(planned_warp_binding::Reference<"get_fleet", FleetPlayerData>(
                                       panel.Get<FleetLocalViewController>()))
                                 : il2cpp::GcHandle{};
    auto current_course  = WarpRoot(deployment.Get<DeploymentManager>()->TryPlannedCourse(fleet_id.value));
    if (!current_context || !current_fleet || !current_course || WarpIdentity(course) != WarpIdentity(current_course)
        || Hub::CurrentSection() != SectionID::Navigation_Galaxy)
      return false;
    const auto current_fleet_id = current_fleet.Get<FleetPlayerData>()->TryId();
    if (!current_fleet_id || current_fleet_id.value != fleet_id.value)
      return false;
    auto       current_path     = WarpRoot(current_course.Get<CourseData>()->TryPath());
    auto       retained_path    = WarpRoot(current_context.template Get<NavigationInteractionUIContext>()->TryPath());
    const auto current_position = current_context.template Get<NavigationInteractionUIContext>()->TryPosition();
    if (!current_path || !retained_path || WarpIdentity(current_path) != WarpIdentity(path)
        || WarpIdentity(retained_path) != WarpIdentity(context_path) || !current_position || !retained_position
        || WarpPosition(current_position.value) != WarpPosition(retained_position.value))
      return false;
    evidence.fleet_identity   = {WarpIdentity(fleet_root), WarpIdentity(current_fleet)};
    evidence.context_identity = {WarpIdentity(context), WarpIdentity(current_context)};
    const auto request        = planned_system_warp::Prepare(evidence);
    return request
           && navigation.Get<NavigationManager>()
                  ->TryMovePlanned({request->system_position.x, request->system_position.y, request->system_position.z},
                                   request->node_id, request->fleet_id)
                  .succeeded;
  } catch (...) {
    return false; // Optional recovery failed; the consumed hidden action is never retried or sent elsewhere.
  }
}

// Acts on whatever other viewer is open: a mining node, a system node, or an empty spot in space. Returns true
// when the press was used.
bool ActOnViewer(const FleetPress& pressed, FleetPlayerData* fleet)
{
  if (auto* mine = unity::Newest<MiningObjectViewerWidget>(); TargetShown(mine, pressed)) {
    if (auto* buttons = mine->scanEngageButtonsWidget(); pressed.secondary && buttons) {
      if (!buttons->Context())
        return false;
      buttons->OnScanButtonClicked();
      return true;
    }
    if (pressed.primary) {
      mine->MineClicked();
      return true;
    }
    return false;
  }

  if (auto* node = unity::Newest<StarNodeObjectViewerWidget>(); node && node->Context()) {
    const bool galaxy     = Hub::CurrentSection() == SectionID::Navigation_Galaxy;
    const auto visibility = pressed.primary ? WarpViewerVisibility(node) : planned_system_warp::Visibility::Unavailable;
    if (planned_system_warp::ViewerEligible(pressed.primary, galaxy, visibility,
                                            Config::Get().control.primary_requires_visible_target)) {
      if (pressed.secondary) {
        node->OnViewButtonActivation();
        return true;
      }
      const auto route = planned_system_warp::RoutePrimary(pressed.primary, pressed.secondary, galaxy, visibility,
                                                           Config::Get().control.primary_requires_visible_target);
      if (route == planned_system_warp::PrimaryRoute::Retained) {
        auto source = WarpRoot(node);
        if (source)
          (void)TryPlannedSystemWarp(fleet, [&] {
            auto* current = source.Get<StarNodeObjectViewerWidget>();
            if (!current || current != unity::Newest<StarNodeObjectViewerWidget>()
                || !current->Is<unity::UnityObject>())
              return il2cpp::CallResult<NavigationInteractionUIContext*>{};
            const auto alive = unity::TryAlive(current);
            if (!alive || !alive.value)
              return il2cpp::CallResult<NavigationInteractionUIContext*>{};
            return planned_warp_binding::Reference<"get_Context", NavigationInteractionUIContext>(
                source.Get<StarNodeObjectViewerWidget>());
          });
        return true;
      }
      if (route == planned_system_warp::PrimaryRoute::Native) {
        node->InitiateWarp();
        return true;
      }
    }
  }

  auto* navigation = unity::Newest<NavigationInteractionUIViewController>();
  if (!navigation || !pressed.primary)
    return false;

  // Mission markers own a separate GO button and native handler, not the ordinary set-course card.
  // Button.Press retains native interactability and semaphore checks; a rejected press stays on this card.
  if (auto* mission = navigation->MissionLocation(); mission && mission->IsShown()) {
    if (auto* button = mission->SetCourseButton())
      button->Press();
    return true;
  }

  auto* armada = unity::Newest<ArmadaObjectViewerWidget>();
  if (!ArmadaViewerShown(armada)) {
    if (Hub::CurrentSection() == SectionID::Navigation_Galaxy && !navigation->IsSetCourseVisible()) {
      auto source = WarpRoot(navigation);
      if (source)
        (void)TryPlannedSystemWarp(fleet, [&] {
          auto* current = source.Get<NavigationInteractionUIViewController>();
          if (!current || current != unity::Newest<NavigationInteractionUIViewController>()
              || !current->Is<unity::UnityObject>())
            return il2cpp::CallResult<NavigationInteractionUIContext*>{};
          const auto alive = unity::TryAlive(current);
          return alive && alive.value ? current->TryContext() : il2cpp::CallResult<NavigationInteractionUIContext*>{};
        });
      return true;
    }
    if (Config::Get().control.primary_requires_visible_target && !navigation->IsSetCourseVisible())
      return false;
    navigation->OnSetCourseButtonClick();
    return true;
  }
  if (auto* join = armada->joinContext(); join && join->Interactable()) {
    armada->ValidateThenJoinArmada();
    return true;
  }
  return false;
}

bool FleetHasQueuedActions(ActionQueueManager* manager, FleetPlayerData* fleet)
{
  if (!manager || !fleet)
    return false;
  const auto index = fleet->TryCall<"get_Index", int32_t>();
  const auto id    = fleet->TryCall<"get_Id", int64_t>();
  if (!index || !id || id.value <= 0)
    return false;
  // The native queue is indexed by dock slot. Never let another ship's queue block this ship's controls.
  auto* queue   = il2cpp::At(manager->battleQueue(), index.value);
  auto* actions = queue && queue->PlayerFleetId() == id.value ? queue->actionQueue() : nullptr;
  if (!actions)
    return false;
  const auto count = actions->TryCall<"get_Count", int32_t>();
  return count && count.value > 0;
}

void ActOnSelectedFleet(FleetPress pressed, const DeferredFleetPress* replay = nullptr)
{
  auto* panel = FleetBarViewController::NewestPanel();
  auto* fleet = panel ? panel->fleet() : nullptr;
  auto* queue = fleet ? ActionQueueManager::Instance() : nullptr;
  // Queue and primary can share a binding. Suppress only primary so another target can still be queued.
  // This check runs on a primary press, never as a per-frame queue scan, and also covers deferred presses.
  if (pressed.primary && Config::Get().control.primary_protects_queue && FleetHasQueuedActions(queue, fleet))
    pressed.primary = false;
  // A deferred target action must retain its exact source; only a fresh primary press may join a wave.
  const auto wave = !replay && pressed.primary ? HandleWaveDefense(true) : WaveInput::None;
  if (wave == WaveInput::Consumed || !fleet || !queue || !pressed.Any())
    return;

  if (replay) {
    if (unity::Time::frameCount() != static_cast<int64_t>(replay->frame) + 1 || replay->fleet.Get() != fleet)
      return;
    auto*      viewer = replay->viewer.Get<PreScanTargetWidget>();
    const auto alive  = unity::TryAlive(viewer);
    if (alive && alive.value && TargetShown(viewer, pressed) && HandleWaveDefense(false) == WaveInput::None)
      (void)ActOnPreScan(viewer, pressed, fleet, queue, replay);
    return; // An expired/replaced target must never fall through to a different visible card or travel action.
  }

  if (pressed.queue_clear) {
    if (wave == WaveInput::None)
      queue->ClearQueue(fleet);
    return;
  }
  const auto state = fleet->CurrentState();
  if (pressed.recall_cancel && (state == FleetState::WarpCharging || state == FleetState::Warping)) {
    panel->CancelButtonClicked();
    return;
  }
  if (wave == WaveInput::Hidden)
    return;

  for (auto* pre_scan : unity::Instances<PreScanTargetWidget>())
    if (TargetShown(pre_scan, pressed) && ActOnPreScan(pre_scan, pressed, fleet, queue))
      return;

  if (ActOnViewer(pressed, fleet))
    return;

  static constexpr std::array kRecallable{FleetState::IdleInSpace, FleetState::Impulsing, FleetState::Mining,
                                          FleetState::Capturing};
  static constexpr std::array kRepairable{FleetState::Docked, FleetState::Destroyed};
  if (pressed.recall && RequestFleetAction(panel, fleet, ActionType::Recall, kRecallable))
    return;
  if (pressed.repair) {
    auto       retained  = il2cpp::GcHandle::Strong(fleet);
    const bool requested = RequestFleetAction(panel, fleet, ActionType::Repair, kRepairable, FleetState::Repairing);
    if (retained && (requested || state == FleetState::Repairing) && panel == FleetBarViewController::NewestPanel()
        && panel->fleet() == retained.Get<FleetPlayerData>())
      BeginRepairShortcut(retained.Get<FleetPlayerData>());
  }
}

// --- Target cargo ---

// A delayed cargo request belongs to the exact visible card, rewards widget and target context. The original
// one-/five-pass retry windows are absolute Unity-frame windows, so skipped shortcut dispatch cannot keep work
// alive indefinitely or transfer it to a newly scanned target.
struct PendingTargetCargo {
  il2cpp::GcHandle viewer, rewards, context, controller;
  int64_t          target_id = 0;
  int32_t          frame = -1, last_frame = -1, remaining_passes = 0;
  bool             automatic = false;
};
auto&    pending_target_cargo     = *new std::vector<PendingTargetCargo>;
uint64_t cargo_request_generation = 0;

void CancelTargetCargo()
{
  pending_target_cargo.clear();
  ++cargo_request_generation; // Also invalidates a detached request being processed inside a reentrant native call.
}
void CancelTargetCargoForWidget(RewardsButtonWidget* widget)
{
  std::erase_if(pending_target_cargo, [widget](const auto& request) { return request.rewards.Get() == widget; });
  ++cargo_request_generation;
}

std::optional<PendingTargetCargo> ObserveTargetCargo(PreScanTargetWidget* pre_scan)
{
  PendingTargetCargo result;
  result.viewer     = WarpRoot(pre_scan);
  auto*      viewer = result.viewer.Get<PreScanTargetWidget>();
  const auto alive  = viewer ? unity::TryAlive(viewer) : il2cpp::CallResult<bool>{};
  const auto active = viewer ? viewer->TryCall<"get_isActiveAndEnabled", bool>() : il2cpp::CallResult<bool>{};
  if (!alive || !alive.value || !active || !active.value || !viewer->IsCardShown())
    return {};
  result.rewards = WarpRoot(viewer->TryRewardsButton());
  if (!result.rewards)
    return {};
  auto* rewards     = result.rewards.Get<RewardsButtonWidget>();
  result.context    = WarpRoot(rewards->TryCall<"get_Context", BattleTargetData*>());
  result.controller = WarpRoot(rewards->TryRewardsController());
  if (!result.context || !result.controller)
    return {};
  const auto id = result.context.Get<BattleTargetData>()->TryCall<"get_TargetID", int64_t>();
  if (!id)
    return {};
  result.target_id = id.value; // An observed zero is not an unavailable station/target observation.
  return result;
}

bool SameCargoSource(const PendingTargetCargo& expected, const PendingTargetCargo& current)
{
  return expected.viewer.Get() == current.viewer.Get() && expected.rewards.Get() == current.rewards.Get()
         && expected.context.Get() == current.context.Get() && expected.controller.Get() == current.controller.Get()
         && expected.target_id == current.target_id;
}

void RetireTargetCargo()
{
  if (pending_target_cargo.empty())
    return;
  const auto frame = unity::Time::frameCount();
  if (!Config::Get().control.hotkeys_enabled || Config::Get().control.use_scopely_hotkeys
      || Shortcut::CaptureBlocksShortcuts() || unity::Key::IsInputFocused()) {
    CancelTargetCargo();
    return;
  }
  std::erase_if(pending_target_cargo,
                [frame](const auto& request) { return frame < request.frame || frame > request.last_frame; });
}

void ScheduleTargetCargo(PendingTargetCargo request, bool automatic, int32_t passes)
{
  const auto frame = unity::Time::frameCount();
  if (frame < 0 || passes < 1 || frame > std::numeric_limits<int32_t>::max() - passes)
    return;
  CancelTargetCargoForWidget(request.rewards.Get<RewardsButtonWidget>());
  request.frame            = frame;
  request.last_frame       = frame + passes;
  request.remaining_passes = passes;
  request.automatic        = automatic;
  pending_target_cargo.push_back(std::move(request));
}

void ToggleTargetCargo()
{
  CancelTargetCargo();
  for (auto* pre_scan : unity::Instances<PreScanTargetWidget>()) {
    auto current = ObserveTargetCargo(pre_scan);
    if (!current)
      continue;
    const auto state = current->controller.Get<VisibilityController>()->TryState();
    if (!state)
      continue;
    if (VisibilityController::IsShown(state.value))
      current->controller.Get<VisibilityController>()->Hide();
    else
      ScheduleTargetCargo(std::move(*current), false, 5);
  }
}

// Whether the target's cargo opens by itself, per the show_*_cargo settings for its kind. Failed field/getter
// reads cannot become a station or hostile classification merely because an unavailable value defaults to null.
bool ShowsCargoByDefault(RewardsButtonWidget* widget)
{
  if (!widget)
    return false;
  if (const auto mining = mining_preview::AutomaticCargo(widget))
    return *mining;
  if (!Config::Get().ui.show_cargo_default)
    return false;
  auto owner  = WarpRoot(widget);
  auto target = owner ? WarpRoot(owner.Get<RewardsButtonWidget>()->TryCall<"get_Context", BattleTargetData*>())
                      : il2cpp::GcHandle{};
  if (!target)
    return false;
  const auto observed_deployed = target.Get<BattleTargetData>()->TryTargetFleetData();
  if (!observed_deployed)
    return false;
  if (!observed_deployed.value)
    return Config::Get().ui.show_station_cargo;
  auto       deployed = WarpRoot(observed_deployed);
  const auto type =
      deployed ? deployed.Get<FleetDeployedData>()->TryFleetType() : il2cpp::CallResult<DeployedFleetType>{};
  if (!type)
    return false;
  switch (type.value) {
    case DeployedFleetType::Player:
      return Config::Get().ui.show_player_cargo;
    case DeployedFleetType::Marauder: {
      const auto observed_hull = deployed.Get<FleetDeployedData>()->TryHull();
      if (!observed_hull)
        return false;
      if (!observed_hull.value)
        return Config::Get().ui.show_hostile_cargo;
      auto       hull = WarpRoot(observed_hull);
      const auto hull_type =
          hull ? hull.Get<HullSpec>()->TryCall<"get_Type", HullType>() : il2cpp::CallResult<HullType>{};
      return hull_type
             && (hull_type.value == HullType::ArmadaTarget ? Config::Get().ui.show_armada_cargo
                                                           : Config::Get().ui.show_hostile_cargo);
    }
    default:
      return false;
  }
}

void ShowPendingTargetCargo()
{
  RetireTargetCargo();
  auto       requests   = std::exchange(pending_target_cargo, {});
  const auto generation = cargo_request_generation;
  const auto frame      = unity::Time::frameCount();
  for (auto& request : requests) {
    if (generation != cargo_request_generation)
      break; // A reentrant bind/cancel owns the new request episode.
    auto current = ObserveTargetCargo(request.viewer.Get<PreScanTargetWidget>());
    if (!current || !SameCargoSource(request, *current)
        || (request.automatic && !ShowsCargoByDefault(current->rewards.Get<RewardsButtonWidget>())))
      continue;
    const auto state = current->controller.Get<VisibilityController>()->TryState();
    if (!state)
      continue;
    // Category getters can reenter native code; verify the card/context once more before showing anything.
    auto confirmed = ObserveTargetCargo(request.viewer.Get<PreScanTargetWidget>());
    if (!confirmed || !SameCargoSource(*current, *confirmed) || generation != cargo_request_generation)
      continue;
    if (!VisibilityController::IsShown(state.value))
      confirmed->controller.Get<VisibilityController>()->Show(true);
    --request.remaining_passes;
    if (generation == cargo_request_generation && request.remaining_passes > 0 && frame < request.last_frame)
      pending_target_cargo.push_back(std::move(request));
  }
}

void ShowCargoByDefault(RewardsButtonWidget* widget)
{
  auto       owner   = WarpRoot(widget);
  auto       context = owner ? WarpRoot(owner.Get<RewardsButtonWidget>()->TryCall<"get_Context", BattleTargetData*>())
                             : il2cpp::GcHandle{};
  auto       cargo   = owner ? WarpRoot(owner.Get<RewardsButtonWidget>()->TryRewardsController()) : il2cpp::GcHandle{};
  const auto alive   = owner ? unity::TryAlive(owner.Get()) : il2cpp::CallResult<bool>{};
  const auto target_id =
      context ? context.Get<BattleTargetData>()->TryCall<"get_TargetID", int64_t>() : il2cpp::CallResult<int64_t>{};
  if (!owner || !context || !cargo || !alive || !alive.value || !target_id
      || !ShowsCargoByDefault(owner.Get<RewardsButtonWidget>()))
    return;
  // Qualify the post-getter episode; callbacks must not open a rebound widget's new target using old policy.
  auto       current_context = WarpRoot(owner.Get<RewardsButtonWidget>()->TryCall<"get_Context", BattleTargetData*>());
  auto       current_cargo   = WarpRoot(owner.Get<RewardsButtonWidget>()->TryRewardsController());
  const auto current_id = current_context ? current_context.Get<BattleTargetData>()->TryCall<"get_TargetID", int64_t>()
                                          : il2cpp::CallResult<int64_t>{};
  if (!current_context || !current_cargo || current_context.Get() != context.Get() || current_cargo.Get() != cargo.Get()
      || !current_id || current_id.value != target_id.value)
    return;
  cargo.Get<VisibilityController>()->Show(true);
  for (auto* pre_scan : unity::Instances<PreScanTargetWidget>()) {
    auto request = ObserveTargetCargo(pre_scan);
    if (request && request->rewards.Get() == owner.Get() && request->context.Get() == context.Get()
        && request->controller.Get() == cargo.Get())
      ScheduleTargetCargo(std::move(*request), true, 1);
  }
}

void RewardsButtonWidget_OnDidBindContext_Hook(auto original, RewardsButtonWidget* _this)
{
  auto owner = WarpRoot(_this);
  CancelTargetCargoForWidget(_this);
  original(_this);
  if (owner)
    ShowCargoByDefault(owner.Get<RewardsButtonWidget>());
}

void PreScanTargetWidget_ShowWithFleet_Hook(auto original, PreScanTargetWidget* _this, void* fleet)
{
  auto owner = WarpRoot(_this);
  original(_this, fleet);
  if (owner) {
    auto rewards = WarpRoot(owner.Get<PreScanTargetWidget>()->TryRewardsButton());
    if (rewards)
      ShowCargoByDefault(rewards.Get<RewardsButtonWidget>());
  }
}

// --- Queue switch ---

// queue_enabled switches the game's action queue off by telling it the queue is locked.
bool ActionQueueManager_IsQueueUnlocked_Hook(auto original, ActionQueueManager* _this)
{ return Config::Get().control.queue_enabled && original(_this); }

// --- Ability buttons ---

using FleetSelectionClock = std::chrono::steady_clock;

struct FleetSelectionSource {
  il2cpp::GcHandle bar, context, slots, fleet;
  int32_t          index = -1;
  int64_t          id    = 0;
};
struct FleetSelectionRepeat {
  il2cpp::GcHandle                bar, context, slots, fleet;
  FleetSelectionClock::time_point when{};
  int32_t                         index = -1;
  int64_t                         id    = 0;
};
// Only weak identities cross frames. A replaced bar, context, array, or fleet must receive an ordinary selection
// before another press can locate it. Process-lifetime storage avoids managed cleanup after runtime shutdown.
auto& fleet_selection_repeat = *new std::optional<FleetSelectionRepeat>;

bool FleetSelectionInputAvailable()
{
  return Config::Get().control.hotkeys_enabled && !Config::Get().control.use_scopely_hotkeys
         && !Shortcut::CaptureBlocksShortcuts() && !unity::Key::IsInputFocused();
}

std::optional<FleetSelectionSource> ObserveFleetSelection(FleetBarViewController* bar, int32_t index)
{
  FleetSelectionSource result;
  result.bar = WarpRoot(bar);
  if (!result.bar || bar != unity::Newest<FleetBarViewController>() || index < 0)
    return {};
  result.context = WarpRoot(bar->TryCall<"get_CanvasContext", FleetBarContext*>());
  if (!result.context)
    return {};
  const auto observed = result.context.Get<FleetBarContext>()->TryCall<"get_FleetData", il2cpp::ArrayObject*>();
  result.slots        = observed ? il2cpp::GcHandle::Strong(observed.value) : il2cpp::GcHandle{};
  const auto slots    = result.slots ? il2cpp::TryReferenceArray<FleetPlayerData*>(result.slots.Get())
                                     : il2cpp::CallResult<il2cpp::Array<FleetPlayerData*>*>{};
  if (!slots || !slots.value || static_cast<size_t>(index) >= slots.value->size())
    return {};
  result.fleet  = WarpRoot((*slots.value)[index]);
  const auto id = result.fleet ? result.fleet.Get<FleetPlayerData>()->TryId() : il2cpp::CallResult<int64_t>{};
  const auto current_context = bar->TryCall<"get_CanvasContext", FleetBarContext*>();
  if (!id || id.value <= 0 || bar != unity::Newest<FleetBarViewController>() || !current_context
      || current_context.value != result.context.Get<FleetBarContext>()
      || (*slots.value)[index] != result.fleet.Get<FleetPlayerData>())
    return {};
  result.index = index;
  result.id    = id.value;
  return result;
}

bool SameFleetSelection(const FleetSelectionSource& expected, const FleetSelectionSource& current)
{
  return expected.bar.Get() == current.bar.Get() && expected.context.Get() == current.context.Get()
         && expected.slots.Get() == current.slots.Get() && expected.fleet.Get() == current.fleet.Get()
         && expected.index == current.index && expected.id == current.id;
}

bool RepeatedFleetSelection(const FleetSelectionSource& current, FleetSelectionClock::time_point now)
{
  if (!fleet_selection_repeat || now < fleet_selection_repeat->when
      || now - fleet_selection_repeat->when >= std::chrono::milliseconds(Config::Get().control.select_timer))
    return false;
  const auto& previous = *fleet_selection_repeat;
  return previous.index == current.index && previous.id == current.id && previous.bar.Get() == current.bar.Get()
         && previous.context.Get() == current.context.Get() && previous.slots.Get() == current.slots.Get()
         && previous.fleet.Get() == current.fleet.Get();
}

void RememberFleetSelection(const FleetSelectionSource& source, FleetSelectionClock::time_point now)
{
  FleetSelectionRepeat next{il2cpp::GcHandle::Weak(source.bar.Get()),
                            il2cpp::GcHandle::Weak(source.context.Get()),
                            il2cpp::GcHandle::Weak(source.slots.Get()),
                            il2cpp::GcHandle::Weak(source.fleet.Get()),
                            now,
                            source.index,
                            source.id};
  fleet_selection_repeat.reset();
  if (next.bar && next.context && next.slots && next.fleet)
    fleet_selection_repeat = std::move(next);
}

void RetireFleetSelection()
{
  if (!fleet_selection_repeat)
    return;
  const auto& source  = *fleet_selection_repeat;
  const auto  now     = FleetSelectionClock::now();
  const bool  expired = now < source.when
                        || now - source.when >= std::chrono::milliseconds(Config::Get().control.select_timer)
                        || !source.bar.Get() || !source.context.Get() || !source.slots.Get() || !source.fleet.Get();
  if (expired || !FleetSelectionInputAvailable())
    fleet_selection_repeat.reset();
}

bool LocateFleetSelection(FleetBarViewController* bar, const FleetSelectionSource* slot = nullptr)
{
  auto       bar_root = WarpRoot(bar);
  auto       panel    = bar_root ? WarpRoot(bar->TryPanel()) : il2cpp::GcHandle{};
  auto       fleet = panel ? WarpRoot(panel.Get<FleetLocalViewController>()->TryCall<"get_fleet", FleetPlayerData*>())
                           : il2cpp::GcHandle{};
  const auto id    = fleet ? fleet.Get<FleetPlayerData>()->TryId() : il2cpp::CallResult<int64_t>{};
  if (!id || id.value <= 0 || (slot && (slot->fleet.Get() != fleet.Get() || slot->id != id.value)))
    return false;
  auto manager = WarpRoot(FleetsManager::Instance());
  if (!manager)
    return false;
  NavigationSectionManager::HideInteraction();
  // Hiding a target card and obtaining the manager may synchronously replace the fleet bar or selected fleet.
  auto current_panel = WarpRoot(bar->TryPanel());
  auto current_fleet =
      current_panel ? WarpRoot(current_panel.Get<FleetLocalViewController>()->TryCall<"get_fleet", FleetPlayerData*>())
                    : il2cpp::GcHandle{};
  const auto current_id = current_fleet ? current_fleet.Get<FleetPlayerData>()->TryId() : il2cpp::CallResult<int64_t>{};
  if (bar != unity::Newest<FleetBarViewController>() || current_panel.Get() != panel.Get()
      || current_fleet.Get() != fleet.Get() || !current_id || current_id.value != id.value
      || !FleetSelectionInputAvailable())
    return false;
  if (slot) {
    const auto current_slot = ObserveFleetSelection(bar, slot->index);
    if (!current_slot || !SameFleetSelection(*slot, *current_slot))
      return false;
  }
  return manager.Get<FleetsManager>()
      ->TryCall<"RequestViewFleet", void(FleetPlayerData*, bool)>(fleet.Get<FleetPlayerData>(), true)
      .succeeded;
}

// The game can leave an ability's button disabled after its cooldown ends; this enables it again once the ability is
// usable. Four checks a second are plenty for a button.
void RecoverAbilityButtons()
{
  if (Shortcut::CaptureBlocksShortcuts())
    return;
  auto bar        = WarpRoot(unity::Newest<FleetBarViewController>());
  auto controller = bar ? WarpRoot(bar.Get<FleetBarViewController>()->TryPanel()) : il2cpp::GcHandle{};
  auto fleet      = controller
                        ? WarpRoot(controller.Get<FleetLocalViewController>()->TryCall<"get_fleet", FleetPlayerData*>())
                        : il2cpp::GcHandle{};
  const auto id   = fleet ? fleet.Get<FleetPlayerData>()->TryId() : il2cpp::CallResult<int64_t>{};
  const auto state = fleet ? fleet.Get<FleetPlayerData>()->TryCall<"get_CurrentState", FleetState>()
                           : il2cpp::CallResult<FleetState>{};
  if (!id || id.value <= 0 || !state
      || (std::to_underlying(state.value) & std::to_underlying(FleetState::CanActivateAbility)) == 0)
    return;
  auto manager = WarpRoot(ActivatedAbilityManager::Instance());
  auto panel   = WarpRoot(controller.Get<FleetLocalViewController>()->TryActionPanel());
  auto canvas =
      panel ? WarpRoot(
                  panel.Get<ShipActionPanelLocalViewController>()->TryCall<"GetComponentInParent", CanvasController*>(
                      CanvasController::Class::TypeObject()))
            : il2cpp::GcHandle{};
  const auto visible =
      canvas ? canvas.Get<CanvasController>()->TryCall<"get_Visible", bool>() : il2cpp::CallResult<bool>{};
  const auto effect =
      panel ? panel.Get<ShipActionPanelLocalViewController>()->TryCall<"HasShipAnActiveAbilityWithActiveEffect", bool>()
            : il2cpp::CallResult<bool>{};
  if (!manager || !visible || !visible.value || !effect || effect.value)
    return;
  // The panel's ability ids and buttons are parallel arrays.
  const auto ids          = panel.Get<ShipActionPanelLocalViewController>()->TryAbilityIds();
  const auto buttons      = panel.Get<ShipActionPanelLocalViewController>()->TryButtons();
  auto       ids_root     = ids ? il2cpp::GcHandle::Strong(ids.value) : il2cpp::GcHandle{};
  auto       buttons_root = buttons ? il2cpp::GcHandle::Strong(buttons.value) : il2cpp::GcHandle{};
  if (!ids_root || !buttons_root)
    return;
  for (size_t index = 0; index < std::min(ids.value->size(), buttons.value->size()); ++index) {
    const auto ability_id = (*ids.value)[index];
    auto       button     = WarpRoot((*buttons.value)[index]);
    auto context = button ? WarpRoot(button.Get<GenericButtonWidget>()->TryCall<"get_Context", GenericButtonContext*>())
                          : il2cpp::GcHandle{};
    const auto active = button ? button.Get<GenericButtonWidget>()->TryCall<"get_isActiveAndEnabled", bool>()
                               : il2cpp::CallResult<bool>{};
    const auto interactable =
        context ? context.Get<GenericButtonContext>()->TryCall<"get_Interactable", bool>() : il2cpp::CallResult<bool>{};
    if (!context || !active || !active.value || !interactable || interactable.value)
      continue;
    const auto observed_timer = panel.Get<ShipActionPanelLocalViewController>()->TryRemainingCooldown(ability_id);
    auto       timer          = observed_timer ? il2cpp::GcHandle::Strong(observed_timer.value) : il2cpp::GcHandle{};
    const auto remaining =
        timer ? timer.Get<TimerDataContext>()->TryRemainingTime() : il2cpp::CallResult<unity::TimeSpan>{};
    // TimeSpan is an eight-byte value in 100 ns ticks. Repair at -1 second or below.
    if (!remaining || remaining.value.ticks > -10'000'000)
      continue;
    const auto ready =
        manager.Get<ActivatedAbilityManager>()->TryCall<"CanUseAbility", bool(FleetPlayerData*, int64_t)>(
            fleet.Get<FleetPlayerData>(), ability_id);
    if (!ready || !ready.value)
      continue;
    // No action is authorized by the old panel after native availability/cooldown calls rebind it or change its data.
    const auto observed_current_timer =
        panel.Get<ShipActionPanelLocalViewController>()->TryRemainingCooldown(ability_id);
    auto current_timer =
        observed_current_timer ? il2cpp::GcHandle::Strong(observed_current_timer.value) : il2cpp::GcHandle{};
    const auto current_remaining = current_timer ? current_timer.Get<TimerDataContext>()->TryRemainingTime()
                                                 : il2cpp::CallResult<unity::TimeSpan>{};
    const auto current_effect =
        panel.Get<ShipActionPanelLocalViewController>()->TryCall<"HasShipAnActiveAbilityWithActiveEffect", bool>();
    const auto current_visible      = canvas.Get<CanvasController>()->TryCall<"get_Visible", bool>();
    const auto current_active       = button.Get<GenericButtonWidget>()->TryCall<"get_isActiveAndEnabled", bool>();
    const auto current_interactable = context.Get<GenericButtonContext>()->TryCall<"get_Interactable", bool>();
    auto       current_controller   = WarpRoot(bar.Get<FleetBarViewController>()->TryPanel());
    auto       current_fleet =
        current_controller
            ? WarpRoot(current_controller.Get<FleetLocalViewController>()->TryCall<"get_fleet", FleetPlayerData*>())
            : il2cpp::GcHandle{};
    const auto current_id =
        current_fleet ? current_fleet.Get<FleetPlayerData>()->TryId() : il2cpp::CallResult<int64_t>{};
    const auto current_state   = current_fleet
                                     ? current_fleet.Get<FleetPlayerData>()->TryCall<"get_CurrentState", FleetState>()
                                     : il2cpp::CallResult<FleetState>{};
    auto       current_panel   = current_controller
                                     ? WarpRoot(current_controller.Get<FleetLocalViewController>()->TryActionPanel())
                                     : il2cpp::GcHandle{};
    const auto current_ids     = panel.Get<ShipActionPanelLocalViewController>()->TryAbilityIds();
    const auto current_buttons = panel.Get<ShipActionPanelLocalViewController>()->TryButtons();
    const auto current_context = button.Get<GenericButtonWidget>()->TryCall<"get_Context", GenericButtonContext*>();
    if (!current_remaining || current_remaining.value.ticks > -10'000'000 || !current_effect || current_effect.value
        || !current_visible || !current_visible.value || !current_active || !current_active.value
        || !current_interactable || current_interactable.value || Shortcut::CaptureBlocksShortcuts()
        || bar.Get() != unity::Newest<FleetBarViewController>() || current_controller.Get() != controller.Get()
        || current_fleet.Get() != fleet.Get() || !current_id || current_id.value != id.value || !current_state
        || (std::to_underlying(current_state.value) & std::to_underlying(FleetState::CanActivateAbility)) == 0
        || current_panel.Get() != panel.Get() || !current_ids || current_ids.value != ids.value || !current_buttons
        || current_buttons.value != buttons.value || (*ids.value)[index] != ability_id
        || (*buttons.value)[index] != button.Get<GenericButtonWidget>() || !current_context
        || current_context.value != context.Get<GenericButtonContext>())
      continue;
    (void)context.Get<GenericButtonContext>()->TryCall<"set_Interactable", void(bool)>(true);
  }
}

void FleetActionMaintenanceFrame()
{
  RetireFleetReplay(); // Also runs in capture/native-hotkey/disabled modes which skip ordinary shortcut dispatch.
  RetireTargetCargo();
  DiscoveryTowFrame(); // Runs in every input mode so disable/capture can retire pending native work.
  RetireFleetSelection();
  AdvanceRepairShortcut();
}

void AbilityButtonsFrame()
{
  static Throttle throttle(std::chrono::milliseconds(250));
  if (throttle.Due())
    RecoverAbilityButtons();
}

bool InstallQueueSwitch()
{
  il2cpp::HookSet hooks("QueueSwitch");
  IL2CPP_STAGE(hooks, ActionQueueManager::Class::Method("IsQueueUnlocked"), ActionQueueManager_IsQueueUnlocked_Hook);
  return hooks.Commit();
}
} // namespace

bool TargetViewerShown()
{ return TargetViewers::AnyShown(); }

void ResetFleetShortcuts()
{
  ResetRepairShortcut();
  free_repair_requests.clear();
  free_repair_observation.reset();
  next_free_repair_check = {};
  pending_replay.reset();
  fleet_selection_repeat.reset();
  CancelTargetCargo();
  // Reload already owns the game's teardown. Retire our coroutine observation without invoking it again.
  auto& tow = DiscoveryTowing();
  ++tow.generation;
  tow.run.reset();
}

bool SelectShipShortcutsAt(FleetSelectionClock::time_point now)
{
  if (!FleetSelectionInputAvailable()) {
    fleet_selection_repeat.reset();
    return false;
  }
  // The number keys select a ship in the fleet bar; pressing the same one again within select_timer flies the
  // camera to it. With disable_preview_locate, the second press only selects while a target card is open.
  constexpr std::array kShips{Action::kSelectShip1, Action::kSelectShip2, Action::kSelectShip3, Action::kSelectShip4,
                              Action::kSelectShip5, Action::kSelectShip6, Action::kSelectShip7, Action::kSelectShip8};
  const bool           tow =
      unity::Key::ModifierHeld(unity::KeyCode::LeftShift) || unity::Key::ModifierHeld(unity::KeyCode::RightShift);
  const auto ship = std::ranges::find_if(
      kShips, [tow](Action action) { return tow ? Shortcut::IsDownWithShift(action) : Shortcut::IsDown(action); });
  if (ship == kShips.end())
    return false;
  const auto index = static_cast<int32_t>(ship - kShips.begin());

  auto fleet_bar = WarpRoot(unity::Newest<FleetBarViewController>());
  if (tow) {
    fleet_selection_repeat.reset();
    if (!fleet_bar) {
      CancelDiscoveryTow();
      return false;
    }
    (void)BeginDiscoveryTow(fleet_bar.Get<FleetBarViewController>(), index);
    return true; // Shift+ship is the tow request, including an unavailable native contract.
  }
  CancelDiscoveryTow(); // Ordinary ship selection must not leave a previous tow pending.

  auto       source = fleet_bar ? ObserveFleetSelection(fleet_bar.Get<FleetBarViewController>(), index) : std::nullopt;
  const auto managed_id = source && source->fleet.Get<FleetPlayerData>()->HasShip() ? source->id : 0;
  if (SelectManagedDock(managed_id)) {
    fleet_selection_repeat.reset();
    return true;
  }
  if (!fleet_bar) {
    fleet_selection_repeat.reset();
    return false;
  }

  const bool can_locate = !Config::Get().ui.disable_preview_locate || !TargetViewerShown();
  const auto selected = can_locate && source && RepeatedFleetSelection(*source, now)
                            ? fleet_bar.Get<FleetBarViewController>()->TryCall<"IsIndexSelected", bool(int32_t)>(index)
                            : il2cpp::CallResult<bool>{};
  if (selected && selected.value) {
    if (!LocateFleetSelection(fleet_bar.Get<FleetBarViewController>(), &*source)) {
      fleet_selection_repeat.reset();
      return true; // Consume this locate without redirecting it to a replacement source.
    }
  } else {
    if (fleet_bar.Get() != unity::Newest<FleetBarViewController>()
        || !fleet_bar.Get<FleetBarViewController>()->TryCall<"RequestSelect", void(int32_t, bool)>(index, false)) {
      fleet_selection_repeat.reset();
      return true;
    }
  }
  source = ObserveFleetSelection(fleet_bar.Get<FleetBarViewController>(), index);
  if (source)
    RememberFleetSelection(*source, now);
  else
    fleet_selection_repeat.reset();
  return true;
}

bool SelectShipShortcuts()
{ return SelectShipShortcutsAt(FleetSelectionClock::now()); }

bool FleetShortcuts()
{
  if (Shortcut::IsDown(Action::kSelectCurrent) && FleetSelectionInputAvailable()) {
    if (LocateFleetSelection(unity::Newest<FleetBarViewController>()))
      return true;
  }
  if (Shortcut::IsDown(Action::kToggleQueue)) {
    auto& queue_enabled = Config::Get().control.queue_enabled;
    gameplay_settings::ToggleBoolean(queue_enabled, gameplay_settings::Boolean::Queue,
                                     [](const gameplay_settings::Key& key, bool value) {
                                       runtime_config::SaveSetting(key.section, key.name, value, key.delay);
                                     });
    ResetQueueRecoveryTracking();
    return true;
  }
  return false;
}

bool FleetActionShortcuts()
{
  // A replay lives for exactly the next frame, whatever that frame does.
  auto replayed = std::exchange(pending_replay, std::nullopt);
  if (unity::Key::IsInputFocused())
    return false;

  const bool repair          = Shortcut::IsDown(Action::kActionRepair);
  const bool repair_speedups = repair && RepairSpeedupsEnabled();
  if (repair_speedups && HandleRepairPopup())
    return true;

  // Side chat leaves the map active. Resolve pointer ownership once for a shared Primary/Add click.
  bool       primary          = Shortcut::IsDown(Action::kActionPrimary);
  bool       queue            = Shortcut::IsDown(Action::kActionQueue);
  const bool keyboard_primary = primary && Shortcut::IsDown(Action::kActionPrimary, false);
  const bool keyboard_queue   = queue && Shortcut::IsDown(Action::kActionQueue, false);
  if ((primary && !keyboard_primary) || (queue && !keyboard_queue)) {
    const auto chat = chat_pointer::OwnsPointer();
    if (!chat || chat.value) {
      primary = keyboard_primary;
      queue   = keyboard_queue;
      replayed.reset();
    }
  }

  // Never retry a popup as Primary after Repair checked it.
  if (primary && !repair_speedups && !Hub::IsInChat()) {
    const auto focus = unity::Key::TryIsInputFocused();
    if (focus && !focus.value) {
      const auto speedup = PressSpeedupPopup(!keyboard_primary);
      if (speedup != SpeedupPress::kAbsent)
        return speedup == SpeedupPress::kPressed || keyboard_primary;
    }
  }

  if (unity::Key::Pressed(unity::KeyCode::Escape) && TargetViewers::HideFirst())
    return true;

  // Escape or the primary action dismisses the golden rewards screen. Down, not Pressed: a held Escape would go
  // back a section every frame while the screen closes.
  if (primary || unity::Key::Down(unity::KeyCode::Escape)) {
    if (auto* rewards = unity::Newest<AnimatedRewardsScreenViewController>(); rewards && rewards->IsActive()) {
      rewards->GoBackToLastSection();
      return true;
    }
  }

  const bool recall = Shortcut::IsDown(Action::kActionRecall);
  FleetPress pressed{
      .primary     = primary,
      .secondary   = Shortcut::IsDown(Action::kActionSecondary),
      .queue       = queue,
      .queue_clear = Shortcut::IsDown(Action::kActionQueueClear),
      // With disable_preview_recall, recall only works while no target card is open.
      .recall        = recall && (!Config::Get().ui.disable_preview_recall || !TargetViewerShown()),
      .recall_cancel = Shortcut::IsDown(Action::kActionRecallCancel),
      .repair        = repair,
  };
  const bool cycle = Shortcut::IsDown(Action::kCycleMiningPreview);
  const bool view  = Shortcut::IsDown(Action::kActionView);
  if (replayed && !pressed.Any() && !recall && !cycle && !view) {
    pressed.primary = replayed->action != DeferredAction::Add;
    pressed.queue   = replayed->action == DeferredAction::Add;
  } else {
    replayed.reset();
  }
  if (pressed.Any() && Hub::IsInSystemOrGalaxyOrStarbase() && !Hub::IsInChat())
    ActOnSelectedFleet(pressed, replayed ? &*replayed : nullptr);

  // Shared defaults preserve V/middle-click, but one press advances only one card.
  const bool mining_cycled = cycle && mining_preview::Cycle();
  if (mining_cycled)
    CancelTargetCargo();
  else if (view)
    ToggleTargetCargo();
  if (!pending_target_cargo.empty())
    ShowPendingTargetCargo();
  return false;
}

void InstallFleetActions()
{
  il2cpp::HookSet hooks("FleetActions");
  IL2CPP_STAGE(hooks, RewardsButtonWidget::Class::Method("OnDidBindContext"),
               RewardsButtonWidget_OnDidBindContext_Hook);
  IL2CPP_STAGE(hooks, PreScanTargetWidget::Class::Method("ShowWithFleet"), PreScanTargetWidget_ShowWithFleet_Hook);
  hooks.Commit();
}

const Feature kQueueSwitch{"QueueSwitch", &Config::Patches::testpatches, InstallQueueSwitch};
// Keep housekeeping under its original startup gate and frame position, independently of optional hook success.
const Feature kFleetActionMaintenance{"FleetActionMaintenance", &Config::Patches::hotkeyhooks, nullptr,
                                      FleetActionMaintenanceFrame};
const Feature kAbilityButtons{"AbilityButtons", &Config::Patches::abilitybuttonrecoveryhooks, nullptr,
                              AbilityButtonsFrame};
const Feature kInstantRepairButton{"InstantRepairButton", &Config::Patches::instantrepairbuttonhooks,
                                   InstallInstantRepairButton, InstantRepairButtonFrame};
