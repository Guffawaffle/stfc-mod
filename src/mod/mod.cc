// The mod's startup: StartMod hooks il2cpp_init, which sets up logging and settings, installs the features, and
// installs the frame tick that runs them.

#include "mod.h"

#include "arena_login.h"
#include "config.h"
#include "features/features.h"
#include "features/notifications.h"
#include "file.h"
#include "frame.h"
#include "frame_callbacks.h"
#include "hook_activity.h"
#include "installation.h"
#include "mod_updates.h"
#include "profile_label.h"
#include "profile_launch.h"
#include "reload.h"
#include "runtime_config.h"
#include "shortcuts.h"
#include "version.h"
#include "wine_compat.h"

#include "game/app.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>
#include <unity/application.h>
#include <unity/input.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#if _WIN32
#include <Windows.h>
#include <spud/memory.h>
#else
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <sys/sysctl.h>
#include <uuid/uuid.h>
#endif

namespace
{
// --- Logging ---

#if __APPLE__
// Compare the loaded GameAssembly slice across Macs without recording local paths or addresses.
std::string GameAssemblyUuid()
{
  Dl_info info{};
  auto*   entry = dlsym(RTLD_DEFAULT, "il2cpp_init");
  if (!entry || !dladdr(entry, &info) || !info.dli_fbase)
    return "unknown";
  const auto* header = static_cast<const mach_header_64*>(info.dli_fbase);
  if (header->magic != MH_MAGIC_64)
    return "unknown";
  auto*       cursor = reinterpret_cast<const uint8_t*>(header + 1);
  const auto* end    = cursor + header->sizeofcmds;
  for (uint32_t i = 0; i < header->ncmds && size_t(end - cursor) >= sizeof(load_command); ++i) {
    const auto* command = reinterpret_cast<const load_command*>(cursor);
    if (command->cmdsize < sizeof(load_command) || command->cmdsize > size_t(end - cursor))
      break;
    if (command->cmd == LC_UUID && command->cmdsize >= sizeof(uuid_command)) {
      uuid_string_t uuid{};
      uuid_unparse_lower(reinterpret_cast<const uuid_command*>(cursor)->uuid, uuid);
      return uuid;
    }
    cursor += command->cmdsize;
  }
  return "unknown";
}
#endif

void ConfigureHookDiagnostics(bool enabled) noexcept
{
  il2cpp::SetHookDiagnostics(enabled);
  if (!enabled)
    return;
  try {
#if __APPLE__
#if __aarch64__
    constexpr auto arch = "arm64";
#else
    int        translated = 0;
    size_t     size       = sizeof(translated);
    const bool rosetta    = sysctlbyname("sysctl.proc_translated", &translated, &size, nullptr, 0) == 0 && translated;
    const auto arch       = rosetta ? "x86_64 (Rosetta)" : "x86_64";
#endif
    spdlog::info("[Diagnostics] hook_failures enabled macOS arch={} GameAssembly UUID={}", arch, GameAssemblyUuid());
#elif _WIN32
    spdlog::info("[Diagnostics] hook_failures enabled Windows arch=x86_64");
#endif
  } catch (...) {
    // Optional diagnostics must not change startup.
  }
}

// Opens the session log, keeping the previous five as <log>.1 (newest) to <log>.5.
void StartLogging()
{
  // File::Log() is UTF-8, and Windows reads a narrow file name in the ANSI code page, so every name here goes
  // through File::FromUtf8.
  const auto                           log = File::Path(File::Log(), true);
  std::optional<std::filesystem::path> fallback;
#if __APPLE__
  // Only ordinary launches used the historic working-directory fallback. Never escape admitted profile or
  // explicit custom routing, whose log location is part of its ownership contract.
  if (!File::HasCustomNames() && !profile_launch::Requested())
    fallback = File::FromUtf8(File::Log());
#endif
  auto opened = File::OpenSessionLog(log, fallback);
  auto logger = std::move(opened.logger);
  logger->sinks().push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
  spdlog::set_default_logger(logger);

  const auto level = File::Trace() ? spdlog::level::trace : File::Debug() ? spdlog::level::debug : spdlog::level::info;
  spdlog::set_level(level);
  spdlog::flush_on(level);
  if (!opened.rotation_error.empty())
    spdlog::warn("could not rotate the log history; appending to the existing log: {}", opened.rotation_error);
  if (!opened.open_error.empty())
    spdlog::warn("preferred ordinary log unavailable; using legacy file or console logging: {}", opened.open_error);
  il2cpp::SetErrorHandler([](std::string_view message) { spdlog::error("{}", message); });
}

// Between the banner, the settings and the install log.
void LogSeparator()
{
  spdlog::info("");
  spdlog::info("=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=-=");
  spdlog::info("");
}

void LogBanner()
{
  if constexpr (sizeof(VERSION_COMMIT_HASH) > 1)
    spdlog::info("Initializing STFC Community Mod ({} [{}])", VER_PRODUCT_VERSION_STR, VERSION_COMMIT_HASH);
  else
    spdlog::info("Initializing STFC Community Mod ({})", VER_PRODUCT_VERSION_STR);
  spdlog::info("");
  spdlog::info("{}", File::Profile().empty() ? "Using standard names" : "Using custom names");
  if (wine_compat::Detected())
    spdlog::info("[Profiles] Wine detected. Profiles disabled. Install mod updates manually.");
  if (profile_launch::Requested())
    spdlog::info("  Profile: {} [{}]", profile_label::SingleLine(File::ProfileDisplayName()), File::Profile());
  spdlog::info("  Log: {}", File::Log());
  spdlog::info("  Cfg: {}", File::Config());
  spdlog::info("  Var: {}", File::Vars());
  spdlog::info("");
  if constexpr (VERSION_PATCH) {
    spdlog::warn("*** NOTE: Beta versions may have unexpected bugs and issues");
    spdlog::info("");
  }
  spdlog::info("Please see https://github.com/netniv/stfc-mod for latest configuration help,");
  spdlog::info("examples and future releases, or visit the STFC Community Mod discord server");
  spdlog::info("at https://discord.gg/PrpHgs7Vjs");
  LogSeparator();
}

// --- Features and the frame tick ---

// Installed in this order, which the log numbers, and their frame work runs in this order too. Grouped by file as
// in features.h. No feature depends on another being installed first; the object tracker leads only so that every
// tracked class is hooked before anything else is.
constexpr const Feature* kFeatures[] = {
    // runtime_config.cc: persistence lifecycle precedes optional gameplay consumers.
    &kRuntimeConfig,
    &kModState,
    // tracked_objects.cc
    &kObjectTracker,
    // action_queue.cc
    &kActionQueueRecovery,
    &kThinQueueProtection,
    &kQueueAddressGuard,
    // anomaly_timer.cc
    &kAnomalyTimer,
    // system_ship_counter.cc
    &kSystemShipCounter,
    // hyperthermic_decay.cc
    &kHyperthermicDecay,
    &kDockTimers,
    // audio.cc
    &kAudio,
    // base_card.cc
    &kBaseCard,
    // buffs.cc
    &kOutOfDockPower,
    &kBuffCrashGuard,
    // camera.cc
    &kZoom,
    &kScrollZoomGuard,
    &kPan,
    &kInteriorZoom,
    // cargo.cc
    &kCargoFormat,
    &kInstantCargo,
    &kCargoIndicators,
    // chat.cc
    &kChat,
    &kChatAvatarRetention,
    &kChatTitles,
    &kPrivateMessageAudio,
    // officer_preview.cc
    &kOfficerPreviewControls,
    // confirmations.cc
    &kForbiddenTechConfirm,
    &kRevealConfirm,
    // error_notices.cc
    &kErrorNotices,
    &kResyncCompletion,
    // cosmetics.cc
    &kNewCosmeticsFirst,
    // dock.cc
    &kPinnedShips,
    &kPinnedShipClick,
    &kShipTechIndicators,
    &kDoubleClickAssign,
    &kAssignOnEnter,
    &kDockSelection,
    // event_milestones.cc
    &kEventMilestones,
    &kEventBucketSummaries,
    &kEventTracker,
    &kEventTrackerProgress,
    &kEventTrackerStandings,
    &kEventTrackerClaims,
    &kDailyGoalTracker,
    // fleet_actions.cc
    &kQueueSwitch,
    &kFleetActionMaintenance,
    &kAbilityButtons,
    &kInstantRepairButton,
    // fleet_notifications.cc: independent polling and depletion-hook availability.
    &kFleetNotifications,
    &kFleetNodeDepletion,
    &kWaveDefenseStart,
    // mining_preview.cc
    &kMiningPreview,
#if defined(STFC_DEVELOPMENT_PACKAGE) && STFC_DEVELOPMENT_PACKAGE
    &kMiningTargetOpc,
#endif
    &kNavigationOrbit,
    // fleet_labels.cc
    &kFleetLabels,
    &kBaseLabels,
    // diplomacy_markers.cc
    &kDiplomacyMarkers,
    &kAllianceDiplomacyIcons,
    // galaxy.cc and galaxy_selection.cc reuse the existing navigation camera/LOD owners.
    &kGalaxyLabels,
    &kGalaxySelection,
    &kShipShortcutBadges,
    // opc_indicators.cc
    &kOpcIndicators,
    // forbidden_tech_ship_name.cc
    &kForbiddenTechShipName,
    // game_config.cc
    &kGameConfigOverrides,
    // haven.cc
    &kHavenZoom,
    &kHavenBuildingName,
    &kDockLetters,
    &kHavenHistory,
    &kHavenShards,
    &kHavenOrbit,
#if __APPLE__
    // mouse_navigation_mac.mm: registers the producer inside the shared input snapshot, ahead of every reader.
    &kMacNavigationMouse,
#endif
    // hotkeys.cc
    &kHotkeys,
    &kKeyboardConfirm,
    &kSettingsTutorialInput,
    // instant_warp.cc
    &kInstantWarp,
    // loading_screens.cc
    &kLoginScreen,
    &kTransitionScreen,
    &kLoadingTips,
    // missions.cc
    &kMissionHud,
    &kDailyClaimFilter,
    // officers.cc
    &kOfficerReset,
    &kOfficerUnavailable,
    &kOfficerHideMax,
    &kOfficerSort,
    &kLowerDecks,
    // search_boxes.cc
    &kArtifactSearch,
    &kBattleLogSearch,
    &kExocompSearch,
    &kStoreSearch,
    &kCanBuildFilter,
    &kTechSearch,
    // officer_presets.cc
    &kOfficerPresetReorder,
#if defined(STFC_AAI_ENABLED)
    // aai.cc: report/Back capabilities and shared-frame readiness are distinct.
    &kAaiReportObserver,
    &kAaiBack,
    &kBattleLogSummary,
#endif
    // settings.cc
    &kNativeSettings,
    &kNativeSettingsValues,
    &kNativeSettingsChoiceDrawer,
    &kNativeSettingsActions,
    &kNativeSettingsTextEntry,
    &kNativeSettingsPages,
    &kNativeSettingsSearch,
    &kStreamerSystem,
    &kStreamerAccountPrivacy,
    &kStreamerSelfProfile,
    &kStreamerBookmarks,
    &kStreamerChatPrivacy,
    // shop.cc
    &kGiftsAutoOpen,
    &kAllianceGamesStore,
    &kRewardTooltipProgress,
    &kShopLimits,
    &kArtifactConversionIcons,
    &kStorePrompt,
    &kAllianceBroadcastConfirm,
    &kBulkSelections,
    &kRefineryPulls,
    &kBulkSelectionHistory,
#if _WIN32
    &kDonationLimit,
#endif
    &kSkipRevealSequence,
    &kArtifactExchange,
    // toasts.cc
    &kToasts,
    // ui_scale.cc
    &kUiScale,
    &kUiScaleCatalogRefresh,
    &kShipIconScale,
    &kShipLabelScale,
// window.cc
#if _WIN32
    &kFreeResize,
    &kCursor,
#endif
    // sync/sync.cc
    &kSync,
};

std::array<InstallGuard, std::size(kFeatures)>        feature_owners;
std::array<FeatureInstallation, std::size(kFeatures)> feature_reports;
InstallGuard                                          features_owner, setup_owner, bootstrap_owner, frame_owner;
InstallGuard                                          reload_owner;
il2cpp::HookInstallResult                             frame_result;
reload::Gate                                         reload_gate;
uint32_t                                             reload_call_depth = 0;
uint64_t                                             reload_generation = 0;
std::chrono::steady_clock::time_point                 reload_started;
bool                                                 reload_wait_reported      = false;
bool                                                 reload_navigation_pending = false;

// Reporting must not let an allocation/logging failure turn uncertain native patches into an ordinary optional
// failure. This is deliberately process-fatal; the M3 profile bootstrap must also stop before login on refusal.
[[noreturn]] void AbortInstallation(const char* phase) noexcept
{
  if (profile_launch::Requested())
    profile_launch::Abort(
        "Required initialization failed or native hooks are indeterminate; the profile launch is stopped.");
  try {
    spdlog::critical("[{}] required initialization failed or native hooks are indeterminate; stopping", phase);
  } catch (...) {
  }
  try {
    ReportStartupFailure("required initialization failed or native hooks are indeterminate; stopping");
  } catch (...) {
  }
  std::abort();
}

void ReportFrameFailure(const char* name, std::exception_ptr error)
{
  try {
    if (error)
      std::rethrow_exception(error);
  } catch (const std::exception& failure) {
    spdlog::warn("[{}] frame callback failed: {}", name, failure.what());
    return;
  } catch (...) {
    spdlog::warn("[{}] frame callback failed with an unknown exception", name);
    return;
  }
  spdlog::warn("[{}] rejected callback registration or recursive dispatch", name);
}

FrameCallbacks& FrameServices()
{
  static FrameCallbacks callbacks(ReportFrameFailure);
  return callbacks;
}

bool RequiredFeaturesReady() noexcept
{
  for (size_t i = 0; i < std::size(kFeatures); ++i) {
    const auto& feature = *kFeatures[i];
    const auto& report  = feature_reports[i];
    if (MustAbortInstallation(report.state, feature.requirement)
        || (feature.requirement == InstallRequirement::kRequired && feature.frame && !report.frame_ready))
      return false;
  }
  return true;
}

// Runs one piece of frame work for `name`. An exception must not unwind into the game's native frame.
template <typename Work> void RunGuarded(const char* name, Work&& work) noexcept
{
  try {
    work();
  } catch (const std::exception& error) {
    try {
      spdlog::warn("[{}] frame update failed: {}", name, error.what());
    } catch (...) {
    }
  } catch (...) {
    try {
      spdlog::warn("[{}] frame update failed with an unknown exception", name);
    } catch (...) {
    }
  }
}

void BeginReload(const char* source, const AppReloadArgs* args = nullptr) noexcept
{
  hook_activity::monitor.Pause();
  const bool first = !reload_gate.suspended;
  reload_gate.Begin();
  if (first) {
    ++reload_generation;
    reload_started            = std::chrono::steady_clock::now();
    reload_wait_reported      = false;
    reload_navigation_pending = true;
    RunGuarded("Reload", [&] {
      spdlog::info("[Reload] session {} starting at {}; suspending mod frame work", reload_generation, source);
    });
  }
#if __APPLE__
  // This also covers fleet alerts when generic toast hooks are disabled.
  mac_banners::Invalidate();
#endif
  arena_login::BeginReload(reload_generation, args);
  // Both teardown stages can run; discard anything a native callback observed between them too. The callbacks
  // only forget native custody and pending work, never invoke the managers the game is about to tear down.
  for (size_t i = 0; i < std::size(kFeatures); ++i)
    if (feature_reports[i].state == InstallState::kInstalled && kFeatures[i]->reset)
      RunGuarded(kFeatures[i]->name, kFeatures[i]->reset);
  RunGuarded("ScreenShortcuts", ResetScreenShortcuts);
  RunGuarded("FleetShortcuts", ResetFleetShortcuts);
}

struct ReloadCallScope {
  ReloadCallScope()
  { ++reload_call_depth; }
  ~ReloadCallScope()
  { --reload_call_depth; }
};

void PrimeApp_DoReload_Hook(auto original, PrimeApp* _this, AppReloadArgs args)
{
  BeginReload("PrimeApp.DoReload", &args);
  ReloadCallScope scope;
  original(_this, args);
}

void MonoSingleton_PrepareAllForReload_Hook(auto original)
{
  BeginReload("MonoSingleton.PrepareAllForReload");
  ReloadCallScope scope;
  original();
}

void ResumeAfterReload(ScreenManager* screen)
{
  // Read existing singletons only: Instance getters can recreate managers in the middle of teardown.
  auto*      sections      = Hub::Sections();
  const auto section       = sections ? sections->CurrentSection() : SectionID::AppInit;
  const auto changing      = sections ? sections->TryIsSectionChangeInProgress() : il2cpp::CallResult<bool>{};
  const bool active_screen = reload_call_depth == 0 && ScreenManager::Existing() == screen;
  const bool ready         = active_screen && sections && changing && !changing.value && section != SectionID::AppInit
                             && section != SectionID::Login && section != SectionID::Reentry
                             && section != SectionID::IntroVideo;
  const auto now           = std::chrono::steady_clock::now();
  if (reload_gate.Tick(ready, std::chrono::duration<double>(now.time_since_epoch()).count())) {
    arena_login::Ready();
    spdlog::info("[Reload] session {} ready after {} ms in section {}; resuming mod frame work", reload_generation,
                 std::chrono::duration_cast<std::chrono::milliseconds>(now - reload_started).count(),
                 static_cast<int32_t>(section));
  } else if (!reload_wait_reported && now - reload_started >= std::chrono::seconds(60)) {
    reload_wait_reported = true;
    spdlog::warn("[Reload] session {} still waiting for readiness in section {}; game updates remain active",
                 reload_generation, static_cast<int32_t>(section));
  }
  if (reload_gate.suspended && active_screen)
    arena_login::Poll(reload_generation, ready);
}

bool ContinueFrameDispatch() noexcept
{ return !reload_gate.suspended; }

#include "screen_manager_update.inc"

void SampleHookActivity(int64_t now) noexcept
{
  using hook_activity::View;
  RunGuarded("HookHealth", [now] {
    auto view = View::Paused;
    if (!reload_gate.suspended && unity::Application::isFocused()) {
      if (auto* sections = Hub::Sections()) {
        const auto changing = sections->TryIsSectionChangeInProgress();
        if (changing && !changing.value) {
          const auto section = sections->CurrentSection();
          if (section == SectionID::Navigation_System)
            view = View::System;
          else if (section == SectionID::Navigation_Galaxy)
            view = View::Galaxy;
        }
      }
    }
    hook_activity::monitor.Sample(
        now, view, [view](const char* name, bool recovered, int64_t seconds, uint32_t misses) {
          if (recovered)
            spdlog::info("[HookHealth] {} resumed", name);
          else
            spdlog::warn("[HookHealth] {} suspected gap on {} map: silent for {}s, unmatched changes={}", name,
                         view == View::System ? "System" : "Galaxy", seconds, misses);
        });
  });
}

// Installs every feature whose [patches] group is on, then the frame tick that runs them.
bool InstallFeatures(const Config& config)
{
  features_owner.Run(true, [&] {
    // Observation/owner binding must survive a disabled optional quit detour,
    // so session-only edits remain protected from unrelated automatic reloads.
    if (!runtime_config::PrepareFrame())
      spdlog::warn("[RuntimeConfig] session reload protection has no frame callback");
    constexpr auto total = std::size(kFeatures);
    bool quit_guard = false;
    spdlog::info("Initializing code hooks:");
#if _WIN32
    // The bootstrap and profile isolation hooks run before this scope.
    spud::process_snapshot_scope process_snapshots;
#endif
    for (size_t i = 0; i < total; ++i) {
      const auto& feature = *kFeatures[i];
      auto&       report  = feature_reports[i];
      report.name         = feature.name;
      const bool enabled  = !feature.group || config.patches.*feature.group;
      try {
        feature_owners[i].Run(enabled, [&] { return !feature.install || feature.install(); });
      } catch (const std::exception& error) {
        if (MustAbortInstallation(feature_owners[i].State(), feature.requirement))
          AbortInstallation(feature.name);
        spdlog::error("[{}] failed to install: {}", feature.name, error.what());
      } catch (...) {
        if (MustAbortInstallation(feature_owners[i].State(), feature.requirement))
          AbortInstallation(feature.name);
        spdlog::error("[{}] failed to install with an unknown exception", feature.name);
      }
      report.state = feature_owners[i].State();
      if (&feature == &kRuntimeConfig)
        quit_guard = report.state == InstallState::kInstalled;
      if (MustAbortInstallation(report.state, feature.requirement))
        AbortInstallation(feature.name);
      if (report.state == InstallState::kSkipped) {
        spdlog::info(" x Skipping {:>2} of {} ({})", i + 1, total, feature.name);
        continue;
      }
      // Logged after installing, so the line says what happened; the reasons for a failure come just before it.
      if (report.state != InstallState::kInstalled) {
        spdlog::warn(" ! Unavailable {:>2} of {} ({})", i + 1, total, feature.name);
        continue;
      }
      spdlog::info(" + Patching {:>2} of {} ({})", i + 1, total, feature.name);
      if (feature.frame) {
        report.frame_registered = RegisterFrameCallback(feature.frame, feature.name);
        if (!report.frame_registered)
          spdlog::warn("[{}] hooks installed but frame callback registration failed", feature.name);
      }
    }
    RunGuarded("ModUpdates", mod_updates::Prepare);
    // Last, so a feature never sees a frame before it is installed. Without the tick nothing polls, and the settings
    // file is only read at startup.
    const auto frame = EnsureFrameTick();
    hook_activity::monitor.Installed(hook_activity::Id::Frame, frame.Installed());
    hook_activity::sample = SampleHookActivity;
    if (config.diagnostics.arena_login || config.diagnostics.arena_retry_once) {
      if (frame.Installed() && EnsureReloadGuards()) {
        RunGuarded("ArenaLogin", [&] {
          arena_login::Install(config.diagnostics.arena_login, config.diagnostics.arena_retry_once, quit_guard);
        });
        if (il2cpp::HookStateIndeterminate())
          AbortInstallation("ArenaLogin");
      } else {
        spdlog::warn("[ArenaLogin] disabled because reload observation is unavailable");
      }
    }
    if (!frame.Installed())
      spdlog::error("the frame tick is not installed: shortcuts, settings reload and frame updates will not run");
    for (size_t i = 0; i < total; ++i) {
      auto& report       = feature_reports[i];
      report.frame_ready = FrameDeliveryReady(report.state, report.frame_registered, frame.Installed());
      if (kFeatures[i]->frame && kFeatures[i]->requirement == InstallRequirement::kRequired && !report.frame_ready)
        AbortInstallation(kFeatures[i]->name);
    }
    return true;
  });
  if (MustAbortInstallation(features_owner.State(), InstallRequirement::kOptional))
    AbortInstallation("Features");
  return features_owner.State() == InstallState::kInstalled;
}

// --- Startup ---

int il2cpp_init_Hook(auto original, const char* domain_name)
{
#if _WIN32 && !defined(NDEBUG)
  AllocConsole();
  FILE* console;
  freopen_s(&console, "CONOUT$", "w", stdout);
#endif

  // Mod setup failures leave an ordinary game running without optional features.
  // Required isolation failures always terminate a named launch before login.
  // Keeping the settings pointer is safe here because only the frame tick reloads, and it is not installed yet.
  const Config* config = nullptr;
  profile_launch::Prepare();
  try {
    setup_owner.Run(true, [&] {
      File::Init();
      StartLogging();
      LogBanner();

      spdlog::info("Loading Configuration...");
      spdlog::info("");
      config = &Config::Get();
      ConfigureHookDiagnostics(config->diagnostics.hook_failures);
      LogSeparator();
      return true;
    });
    if (setup_owner.State() == InstallState::kInstalled)
      config = &Config::Get();
  } catch (const std::exception& error) {
    config = nullptr;
    if (il2cpp::HookStateIndeterminate())
      AbortInstallation("Setup");
    // The file logger may not exist; spdlog falls back to its console logger.
    try {
      spdlog::error("setup failed, so no features are installed: {}", error.what());
    } catch (...) {
    }
  } catch (...) {
    config = nullptr;
    if (il2cpp::HookStateIndeterminate())
      AbortInstallation("Setup");
    try {
      spdlog::error("setup failed, so no features are installed");
    } catch (...) {
    }
  }

  if (il2cpp::HookStateIndeterminate() || (!config && !RequiredFeaturesReady()))
    AbortInstallation("Setup");
  if (!config && profile_launch::Requested())
    profile_launch::Abort("The requested profile's configuration/bootstrap could not be initialized.");

  // Bindings resolve against the runtime's metadata, so nothing is installed before the domain exists.
  int result;
  try {
    result = original(domain_name);
  } catch (...) {
    if (profile_launch::Requested())
      profile_launch::Abort("The game runtime threw before profile isolation could be installed.");
    throw; // Preserve the game's own ordinary-launch exception behavior.
  }
  if (!profile_launch::RuntimeInitialized(result != 0))
    return result;
  profile_launch::Install();
  if (!config)
    return result;

  try {
    if (!InstallFeatures(*config)) {
      if (!RequiredFeaturesReady())
        AbortInstallation("Features");
      return result;
    }
  } catch (...) {
    // Even an exception from reporting must not bypass a required phase/frame check. Not-yet-attempted required
    // features remain incomplete; previously installed optional hooks are not advertised as rolled back.
    if (il2cpp::HookStateIndeterminate() || !RequiredFeaturesReady())
      AbortInstallation("Features");
    try {
      spdlog::error("feature initialization did not complete; no further feature installation is attempted");
    } catch (...) {
    }
    return result;
  }

  RunGuarded("Initialization reporting", [&] {
    spdlog::info("");
    if constexpr (VERSION_PATCH)
      spdlog::info("Initialized beta version {}.{}.{} (Patch {})", VERSION_MAJOR, VERSION_MINOR, VERSION_REVISION,
                   VERSION_PATCH);
    else
      spdlog::info("Initialized release version {}.{}.{}", VERSION_MAJOR, VERSION_MINOR, VERSION_REVISION);
    spdlog::info("FrameTick delivery: {}", frame_result.Installed() ? "ready" : "unavailable");
    LogSeparator();
  });

  return result;
}
} // namespace

bool RegisterFrameCallback(ScreenManagerUpdateCallback callback, const char* name) noexcept
{
  try {
    return !il2cpp::HookStateIndeterminate() && FrameServices().Register(callback, name);
  } catch (...) {
    return false;
  }
}

il2cpp::HookInstallResult FrameTickInstallation()
{ return frame_result; }

bool ModSessionSuspended() noexcept
{ return reload_gate.suspended; }

bool FrameDeliveryAvailable() noexcept
{
  return !il2cpp::HookStateIndeterminate() && !reload_gate.suspended
         && FrameDispatchReady(features_owner.State(), frame_result.Installed());
}

bool EnsureReloadGuards()
{
  try {
    reload_owner.Run(true, [] {
      il2cpp::HookSet hooks("ReloadGuards");
      IL2CPP_STAGE_AT(hooks, il2cpp::CheckedEntry(PrimeApp::Class::Method<void(AppReloadArgs)>("DoReload")),
                     PrimeApp_DoReload_Hook);
      IL2CPP_STAGE_AT(hooks,
                     il2cpp::CheckedEntry(MonoSingletonBase::StaticMethod<void()>("PrepareAllForReload")),
                     MonoSingleton_PrepareAllForReload_Hook);
      return hooks.Commit();
    });
  } catch (...) {
    if (il2cpp::HookStateIndeterminate())
      AbortInstallation("ReloadGuards");
  }
  if (MustAbortInstallation(reload_owner.State(), InstallRequirement::kOptional))
    AbortInstallation("ReloadGuards");
  return reload_owner.State() == InstallState::kInstalled;
}

il2cpp::HookInstallResult EnsureFrameTick()
{
  try {
    frame_owner.Run(true, [&] {
      il2cpp::HookSet hooks("FrameTick");
      IL2CPP_STAGE(hooks, ScreenManager::Class::Method("Update"), ScreenManager_Update_Hook);
      frame_result = hooks.CommitDetailed();
      return frame_result.Installed();
    });
  } catch (const std::exception& error) {
    if (il2cpp::HookStateIndeterminate())
      AbortInstallation("FrameTick");
    frame_result = {il2cpp::HookInstallState::kRejected};
    try {
      spdlog::error("[FrameTick] initialization failed: {}", error.what());
    } catch (...) {
    }
  } catch (...) {
    if (il2cpp::HookStateIndeterminate())
      AbortInstallation("FrameTick");
    frame_result = {il2cpp::HookInstallState::kRejected};
    try {
      spdlog::error("[FrameTick] initialization failed with an unknown exception");
    } catch (...) {
    }
  }
  if (MustAbortInstallation(frame_owner.State(), InstallRequirement::kOptional))
    AbortInstallation("FrameTick");
  // Lifecycle observations are an optional independent transaction. Missing reload metadata must not roll back
  // the already installed frame anchor or its unrelated services; uncertain native state still fails closed.
  if (frame_result.Installed())
    EnsureReloadGuards();
  return frame_result;
}

std::span<const FeatureInstallation> FeatureInstallations()
{ return feature_reports; }

void StartMod()
{
  try {
    bootstrap_owner.Run(true, [&] {
      profile_launch::Initialize();
#if _WIN32
      auto assembly = LoadLibraryA("GameAssembly.dll");
#else
  char     executable[PATH_MAX];
  uint32_t size = sizeof(executable);
  if (_NSGetExecutablePath(executable, &size) != 0) {
    ReportStartupFailure("the executable path does not fit");
    return false;
  }
  const auto assembly_path = std::filesystem::path(executable).parent_path() / "../Frameworks/GameAssembly.dylib";
  auto       assembly      = dlopen(assembly_path.c_str(), RTLD_LAZY | RTLD_GLOBAL);
#endif

      if (!assembly) {
        ReportStartupFailure("failed to load GameAssembly");
        return false;
      }

      try {
        il2cpp::Initialize(assembly);
#if _WIN32
        auto il2cpp_init = reinterpret_cast<void*>(GetProcAddress(assembly, "il2cpp_init"));
#else
    auto il2cpp_init = dlsym(assembly, "il2cpp_init");
#endif
        il2cpp::HookSet hooks("il2cpp_init");
        IL2CPP_STAGE_AT(hooks, il2cpp_init, il2cpp_init_Hook);
        if (!hooks.Commit()) {
          ReportStartupFailure("failed to hook il2cpp_init");
          return false;
        }
      } catch (const std::exception& error) {
        if (il2cpp::HookStateIndeterminate())
          AbortInstallation("il2cpp_init");
        ReportStartupFailure(std::format("failed to hook il2cpp_init: {}", error.what()).c_str());
        return false;
      }
      return true;
    });
  } catch (...) {
    if (profile_launch::Requested())
      profile_launch::Abort("The required profile runtime bootstrap failed before isolation was ready.");
    if (il2cpp::HookStateIndeterminate())
      AbortInstallation("Bootstrap");
    try {
      ReportStartupFailure("mod bootstrap failed; no further initialization is attempted");
    } catch (...) {
    }
  }
  if (MustAbortInstallation(bootstrap_owner.State(), InstallRequirement::kOptional))
    AbortInstallation("Bootstrap");
  if (profile_launch::Requested() && MustAbortInstallation(bootstrap_owner.State(), InstallRequirement::kRequired))
    profile_launch::Abort("The required profile runtime bootstrap could not be installed.");
}
