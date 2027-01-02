#pragma once

// The mod's features: the descriptors mod.cc installs, and the few calls one feature makes into another, mostly
// from the shortcut dispatch in hotkeys.cc. Grouped by the file that defines them.

#include "config.h"
#include "installation.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

struct BattleResultHeader;
std::string BattleEnemyName(int64_t loca_id);
std::string BattleHullName(BattleResultHeader* header, int64_t hull_id);

struct NavigationZoom;
struct NavigationFleetWidget;
struct OrbitFrameProvider;
struct ShopListScrollerViewController;
namespace il2cpp
{
struct Object;
}
namespace unity
{
struct Camera;
}
enum class NodeDepth : int32_t;

// What mod.cc installs. Only the [patches] groups decide what is installed, so a clash with another mod or a game
// update can be switched off; feature settings are read inside the hooks, so features switch on and off at runtime.
struct Feature {
  // Names the feature in the install log, and tags its own log lines: "[Name] ...".
  const char* name;
  // The [patches] group that installs it; null for the few that always install.
  bool Config::Patches::* group;
  // Installs its hooks; false when they did not go in, after the library or the feature has said why. Null for frame
  // work that needs no hooks.
  bool (*install)();
  // Runs every frame from the frame tick once installed, in every hotkey mode, before the shortcuts. Never runs for a
  // feature that failed to install. Returns at once when its feature is off.
  void (*frame)() = nullptr;
  // Required bootstrap phases fail closed. Existing gameplay features are optional; Profiles' three-phase
  // bootstrap remains outside this table and must use the same required-failure policy when integrated.
  InstallRequirement requirement = InstallRequirement::kOptional;
  // Forget session-owned state before the game tears down managers. Must not invoke game objects.
  void (*reset)() = nullptr;
};

struct FeatureInstallation {
  const char*  name             = nullptr;
  InstallState state            = InstallState::kNotAttempted;
  bool         frame_registered = false;
  bool         frame_ready      = false;
};

// Bootstrap/game thread only. Installation and frame delivery are separate observations, including when a
// feature's hooks installed but the one shared FrameTick did not. No initialization is triggered by this query.
std::span<const FeatureInstallation> FeatureInstallations();

inline bool FeatureInstalled(std::string_view name, bool needs_frame)
{
  return std::ranges::any_of(FeatureInstallations(), [name, needs_frame](const FeatureInstallation& feature) {
    return feature.name && name == feature.name && feature.state == InstallState::kInstalled
           && (!needs_frame || feature.frame_ready);
  });
}

// aai.cc: the private native product owns its two callbacks; host-owned
// transactions, per-target reporting and the shared frame owner stay central.
#if defined(STFC_AAI_ENABLED)
extern const Feature kAaiReportObserver;
extern const Feature kAaiBack;
extern const Feature kBattleLogSummary;
#endif

// runtime_config.cc: registered-key saves and native quit/drain lifecycle.
extern const Feature kRuntimeConfig;
extern const Feature kModState;
extern const Feature kFleetNotifications;
extern const Feature kFleetNodeDepletion;
extern const Feature kWaveDefenseStart;

// Frame work that only needs to run every so often, such as a scan of the UI. Game thread only.
class Throttle
{
public:
  explicit Throttle(std::chrono::steady_clock::duration interval)
      : interval_(interval)
  {
  }
  // True on the first call, then at most once per interval.
  bool Due()
  {
    const auto now = std::chrono::steady_clock::now();
    if (now < next_)
      return false;
    next_ = now + interval_;
    return true;
  }

private:
  std::chrono::steady_clock::duration   interval_;
  std::chrono::steady_clock::time_point next_{};
};

// action_queue.cc. Shared installers check native metadata and macOS entry fit before staging.
extern const Feature kActionQueueRecovery;
extern const Feature kThinQueueProtection;
extern const Feature kQueueAddressGuard;
// Forgets the pending recovery attempts when the queue is switched off or on. Never touches the game's queues.
void ResetQueueRecoveryTracking();

// anomaly_timer.cc
extern const Feature kAnomalyTimer;

// system_ship_counter.cc: client-known player ships, independent of AAI.
extern const Feature kSystemShipCounter;

// hyperthermic_decay.cc: player-wide Beam Amplifiers and selected ship buffs.
extern const Feature kHyperthermicDecay;
extern const Feature kDockTimers;
bool                 RefreshSystemAbilityTooltip(il2cpp::Object* trigger);

// audio.cc
extern const Feature kAudio;

// base_card.cc
extern const Feature kBaseCard;

// buffs.cc
extern const Feature kOutOfDockPower;
extern const Feature kBuffCrashGuard;

// camera.cc
extern const Feature kZoom;
extern const Feature kScrollZoomGuard;
extern const Feature kPan;
extern const Feature kInteriorZoom;
// Station interior and Haven share one native blend callback, with independent installation flags.
bool EnsureCameraBlendZoom();
bool InteriorZoomInstalled();
bool StationOrbitInputInstalled();
struct OrbitFrameProvider;
void ApplyStationInteriorPan(OrbitFrameProvider* provider);
void UpdateStationInteriorCamera();
void ResetStationInteriorCamera();
// Fresh pan speed for this camera's own depth; unrelated or unknown depths retain native speed.
float CameraPanSpeed(NodeDepth depth, float system_speed, float galaxy_speed);

// cargo.cc
extern const Feature kCargoFormat;
extern const Feature kInstantCargo;
extern const Feature kCargoIndicators;
void                 ResetCargoDiagnostics();

// chat.cc
extern const Feature kChat;
extern const Feature kAllianceBroadcastConfirm;
extern const Feature kChatAvatarRetention;
extern const Feature kChatTitles;
extern const Feature kPrivateMessageAudio;
extern const Feature kStreamerBookmarks;
extern const Feature kStreamerChatPrivacy;
bool                 PrivateMessageAudioAvailable();
// Opens chat, or focuses side chat's input. Never swallows the key.
void OpenChatShortcut();
// In chat, the channel shortcuts. True when the key was used.
bool ChatChannelShortcuts();

// officer_preview.cc
extern const Feature kOfficerPreviewControls;
// The shared native orbit hook calls this wrapper once, before Haven's post-constraint step.
void UpdateOfficerPreviewNativeConstraints(void (*original)(OrbitFrameProvider*, unity::Camera*),
                                           OrbitFrameProvider* provider, unity::Camera* camera);

// confirmations.cc
extern const Feature kForbiddenTechConfirm;
extern const Feature kRevealConfirm;

// error_notices.cc
extern const Feature kErrorNotices;
extern const Feature kResyncCompletion;
enum class ResyncResult { Requested, CoolingDown, Busy, Unavailable };
// Game thread only. Requests one native refresh without emitting UI or retrying.
ResyncResult RequestGameResync();
void GameResyncShortcut();

// cosmetics.cc
extern const Feature kNewCosmeticsFirst;

// dock.cc
extern const Feature kPinnedShips;
extern const Feature kPinnedShipClick;
extern const Feature kShipTechIndicators;
bool                 EnsureShipTileBinding();
extern const Feature kDoubleClickAssign;
extern const Feature kAssignOnEnter;
extern const Feature kDockSelection;
// Select a docked fleet in Manage. True when the shown screen consumes the shortcut.
bool SelectManagedDock(int64_t fleet_id);

// event_milestones.cc
extern const Feature kEventMilestones;
extern const Feature kEventBucketSummaries;
extern const Feature kEventTracker;
extern const Feature kEventTrackerProgress;
extern const Feature kEventTrackerStandings;
extern const Feature kEventTrackerClaims;
extern const Feature kDailyGoalTracker;
bool                 EventTrackerShortcut();

// fleet_actions.cc
extern const Feature kQueueSwitch;
extern const Feature kFleetActionMaintenance;
extern const Feature kAbilityButtons;
extern const Feature kInstantRepairButton;
// The pre-scan cargo hooks; installed with the hotkeys.
void InstallFleetActions();
// A target or object viewer card is open in space.
bool TargetViewerShown();
// The number keys. True when the key was used.
bool SelectShipShortcuts();
// Discard deferred actions and double-tap selection state before an in-process game reload.
void ResetFleetShortcuts();
// Select current and the queue switch. True when the key was used.
bool FleetShortcuts();
// The actions on the selected fleet and the open viewer. True when the key must not reach the game.
bool FleetActionShortcuts();

// diplomacy_markers.cc
extern const Feature kDiplomacyMarkers;
extern const Feature kAllianceDiplomacyIcons;

// fleet_labels.cc
bool                 EnsureNavigationFleetLifecycle();
bool                 EnsureNavigationLodUpdates();
bool                 EnsureNavigationVisibilityUpdates();
void*                NavigationVisibilityEntry();
bool                 EnsureNavigationZoomUpdates();
extern const Feature kFleetLabels;
extern const Feature kBaseLabels;
extern const Feature kGalaxyLabels;
extern const Feature kGalaxySelection;
extern const Feature kShipShortcutBadges;
// Fed by camera.cc's zoom hooks: the camera's depth on each update and system entry, then its zoom after the
// game's own update.
void FleetLabelsFollowDepth(NavigationZoom* zoom, NodeDepth depth);
void FleetLabelsAfterZoom(NavigationZoom* zoom);
// Queue label reapplication for the next live system camera update.
void RefreshFleetLabelControls();

// opc_indicators.cc
extern const Feature kOpcIndicators;

// mining_preview.cc
extern const Feature kMiningPreview;
#if defined(STFC_DEVELOPMENT_PACKAGE) && STFC_DEVELOPMENT_PACKAGE
extern const Feature kMiningTargetOpc;
#endif

// navigation_orbit.cc
extern const Feature kNavigationOrbit;

// forbidden_tech_ship_name.cc
extern const Feature kForbiddenTechShipName;

// game_config.cc
extern const Feature kGameConfigOverrides;

// haven.cc
// nullopt falls through to the usual exit policy, false defers to an overlaid native dialog.
std::optional<bool>  HavenCardEscape();
extern const Feature kHavenZoom;
extern const Feature kHavenBuildingName;
extern const Feature kDockLetters;
bool                 DockLetterTrackingAvailable();
extern const Feature kHavenHistory;
extern const Feature kHavenShards;
extern const Feature kArtifactConversionIcons;

// haven_orbit.cc shares camera.cc's single native constraint owner.
extern const Feature kHavenOrbit;
bool                 EnsureOrbitConstraints();

// hotkeys.cc
bool                 TryReserveBulkClaim();
bool                 ShortcutOverlayOpen(bool purchase = false);
extern const Feature kHotkeys;
extern const Feature kKeyboardConfirm;
extern const Feature kSettingsTutorialInput;
// Settings navigation owns any temporary tutorial-input suspension until normal exit or session teardown.
void ShowSettings();
// The shortcut dispatch for one frame, run by the frame tick. True when the game's own ScreenManager.Update must
// not run, so it does not handle the key as well. False until kHotkeys is installed.
bool HandleShortcuts();

// instant_warp.cc
extern const Feature kInstantWarp;
// Steps auto_confirm_instant_warp through none, warp and jump, until the next settings reload.
void CycleInstantWarpConfirmation();

// keybind_badges.cc, installed with the hotkeys.
void InstallKeybindBadges();
// Toggles the game's keybind badges. False when the badges are not the mod's, so the key is not used.
bool ToggleKeybindBadges();
void HideKeybindBadges();

// loading_screens.cc
extern const Feature kLoginScreen;
extern const Feature kTransitionScreen;
extern const Feature kLoadingTips;

// missions.cc
extern const Feature kMissionHud;
extern const Feature kDailyClaimFilter;
namespace mission_hud
{
bool Available() noexcept;
// Native refresh/application rejects reentrant preference changes.
bool CanChange() noexcept;
// Re-run the native setup paths on weakly tracked, currently enabled HUDs.
void Refresh() noexcept;
} // namespace mission_hud

// officers.cc
extern const Feature kOfficerReset;
extern const Feature kOfficerUnavailable;
extern const Feature kOfficerSort;
extern const Feature kLowerDecks;
// officer_presets.cc: local ordering; native save and state-file receipts remain separate.
extern const Feature kOfficerPresetReorder;

// settings.cc: native FC/FT confirmation core; full Mod Settings pages are restored separately.
extern const Feature kNativeSettings;
extern const Feature kNativeSettingsValues;
extern const Feature kNativeSettingsChoiceDrawer;
extern const Feature kNativeSettingsActions;
extern const Feature kNativeSettingsTextEntry;
extern const Feature kNativeSettingsPages;
extern const Feature kNativeSettingsSearch;

// streamer_account.cc
extern const Feature kStreamerSystem;
extern const Feature kStreamerAccountPrivacy;
// streamer_self_profile.cc
extern const Feature kStreamerSelfProfile;

// screens.cc: shortcut helpers only, so no descriptor.
// Presses a button a screen shortcut opened a screen for, once the screen is up. True when one was pressed.
bool PressAwaitedButton();
// Input capture retires deferred screen requests without pressing a native button.
void CancelAwaitedButton();
void RegisterNativeSearchFields();
void ResetScreenShortcuts();
// The shortcuts that open, step through, or search game screens. True when the key must not reach the game.
bool ScreenShortcuts();
void LateScreenShortcut();

// search_boxes.cc
extern const Feature kArtifactSearch;
extern const Feature kBattleLogSearch;
extern const Feature kExocompSearch;
extern const Feature kStoreSearch;
extern const Feature kCanBuildFilter;
extern const Feature kOfficerHideMax;
extern const Feature kTechSearch;
// Filters a store's cards by the store search once it has regenerated them.
struct ShopListScrollerViewController;
void StoreSearchRegenerated(ShopListScrollerViewController* store);

// shop.cc
bool                 RefineryShortcuts();
extern const Feature kGiftsAutoOpen;
extern const Feature kShopLimits;
struct RefineSelectionHeader;
struct BundleDataWidget;
void                   BulkOfferBinding(BundleDataWidget* card, bool bound);
RefineSelectionHeader* CurrentBulkSelectionHeader();
bool                   BulkClaimMenuOpen();
void                   CloseBulkClaimMenu();
void                   ClearBulkClaimData(bool factions, bool history);
extern const Feature   kBulkSelectionHistory;
extern const Feature   kBulkSelections;
extern const Feature   kRefineryPulls;
void                   PullsAheadSelectionChanged();
bool                   PullsAheadDetailsOpen();
void                   ClosePullsAheadDetails();
extern const Feature   kStorePrompt;
#if _WIN32
extern const Feature kDonationLimit;
#endif
extern const Feature kSkipRevealSequence;
extern const Feature kArtifactExchange;
enum class SpeedupPress { kAbsent, kBlocked, kPressed };
// Uses the visible native button. A mouse shortcut must target that exact button.
SpeedupPress PressSpeedupPopup(bool mouse);
struct FleetPlayerData;
struct RepairJob;
// Read-only. The selected repair's own popup permits only a free finish.
enum class RepairSurface { kBlocked, kPanel, kPopup };
RepairSurface InspectRepairSurface(FleetPlayerData* fleet, RepairJob* job);
// Without a selected fleet or permission to apply, only check whether a popup owns the shortcut.
SpeedupPress PressRepairSpeedup(FleetPlayerData* fleet, bool apply, bool mouse = false);
// reward_tooltip_progress.cc
extern const Feature kRewardTooltipProgress;
// alliance_store.cc
extern const Feature kAllianceGamesStore;

// toasts.cc
extern const Feature kToasts;

// tracked_objects.cc
extern const Feature kObjectTracker;
bool                 FleetMeshSelectorTrackingAvailable();
bool                 InventoryListTrackingAvailable();
bool                 InventoryPopupTrackingAvailable();

// ui_scale.cc
extern const Feature kUiScale;
extern const Feature kUiScaleCatalogRefresh;
extern const Feature kShipIconScale;
extern const Feature kShipLabelScale;
void                 BindShipLabelScale(NavigationFleetWidget* widget);
void                 ReleaseShipLabelScale(NavigationFleetWidget* widget);
// AT and compensated menus observe the same native catalog rebuild through one terminal hook owner.
bool EnsureShopCatalogRegeneration();
void UiScaleCatalogRegenerated(ShopListScrollerViewController* controller);
// Classifies the foreground activity when a scale shortcut is pressed.
enum class UiScaleGroup { None, Hud, Menu };
struct UiScaleContext {
  UiScaleGroup group   = UiScaleGroup::None;
  int32_t      section = 0, canvas_id = 0;
  bool         operator==(const UiScaleContext&) const = default;
};
UiScaleContext CurrentUiScaleContext();
// Steps and saves the chosen scale.
void AdjustUiScale(bool up, UiScaleGroup group = UiScaleGroup::Hud);
void AdjustUiShipScale(bool up);
void AdjustUiShipIconScale(bool up);
void AdjustUiShipLabelScale(bool up);
void AdjustUiSideChatScale(bool up);
// Exact Settings edits use the same loaded-model refresh as the ship-scale shortcut. Persistence remains with caller.
bool SetUiShipScale(float value);
// The startup chat width supplies a new preference for the native side frame.
void UiScaleChatWidthInitialized(float width);

// window.cc. Resizing and the cursor are Windows only.
#if _WIN32
extern const Feature kFreeResize;
extern const Feature kCursor;
#endif
// The monitor's physical-to-logical pixel ratio on Windows; 1 elsewhere. Cached until `refresh`.
float WindowDpiScale(bool refresh = false);

// sync/sync.cc
extern const Feature kSync;

#if __APPLE__
// mouse_navigation_mac.mm
extern const Feature kMacNavigationMouse;
bool                 MacNavigationMouseAvailable() noexcept;
#endif
