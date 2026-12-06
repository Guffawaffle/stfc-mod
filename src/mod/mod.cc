// The mod's startup: StartMod hooks il2cpp_init, which sets up logging and settings, installs the features, and
// installs the frame tick that runs them.

#include "mod.h"

#include "config.h"
#include "features/features.h"
#include "file.h"
#include "frame.h"
#include "frame_callbacks.h"
#include "installation.h"
#include "mod_updates.h"
#include "profile_label.h"
#include "profile_launch.h"
#include "reload.h"
#include "runtime_config.h"
#include "shortcuts.h"
#include "version.h"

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
#else
#include <dlfcn.h>
#include <limits.h>
#include <mach-o/dyld.h>
#endif

namespace
{
// --- Logging ---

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
  if constexpr (VERSION_PATCH && sizeof(VERSION_COMMIT_HASH) > 1)
    spdlog::info("Initializing STFC Community Mod ({} [{}])", VER_PRODUCT_VERSION_STR, VERSION_COMMIT_HASH);
  else
    spdlog::info("Initializing STFC Community Mod ({})", VER_PRODUCT_VERSION_STR);
  spdlog::info("");
  spdlog::info("{}", File::Profile().empty() ? "Using standard names" : "Using custom names");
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
#if _WIN32
    &kInstantCargo,
#endif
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
    // dock.cc
    &kPinnedShips,
    &kPinnedShipClick,
    &kShipTechIndicators,
    &kDoubleClickAssign,
    &kAssignOnEnter,
    &kDockSelection,
    // fleet_actions.cc
    &kQueueSwitch,
    &kFleetActionMaintenance,
    &kAbilityButtons,
    &kInstantRepairButton,
    // fleet_notifications.cc: independent polling and depletion-hook availability.
    &kFleetNotifications,
    &kFleetNodeDepletion,
    // mining_preview.cc
    &kMiningPreview,
#if defined(STFC_DEVELOPMENT_PACKAGE) && STFC_DEVELOPMENT_PACKAGE
    &kMiningTargetOpc,
#endif
    &kNavigationOrbit,
    // fleet_labels.cc
    &kFleetLabels,
    &kBaseLabels,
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
    &kHavenHistory,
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
    &kOfficerSort,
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
    &kNativeSettingsActions,
    &kNativeSettingsTextEntry,
    &kNativeSettingsPages,
    &kNativeSettingsSearch,
    &kStreamerAccountPrivacy,
    &kStreamerSelfProfile,
    &kStreamerChatPrivacy,
    // shop.cc
    &kGiftsAutoOpen,
    &kAllianceGamesStore,
    &kRewardTooltipProgress,
    &kShopLimits,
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

void BeginReload(const char* source) noexcept
{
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
  BeginReload("PrimeApp.DoReload");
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
  auto*      sections = Hub::Sections();
  const auto section  = sections ? sections->CurrentSection() : SectionID::AppInit;
  const auto changing = sections ? sections->TryIsSectionChangeInProgress() : il2cpp::CallResult<bool>{};
  const bool ready = reload_call_depth == 0 && sections && ScreenManager::Existing() == screen && changing
                     && !changing.value && section != SectionID::AppInit && section != SectionID::Login
                     && section != SectionID::Reentry && section != SectionID::IntroVideo;
  const auto now = std::chrono::steady_clock::now();
  if (reload_gate.Tick(ready, std::chrono::duration<double>(now.time_since_epoch()).count())) {
    spdlog::info("[Reload] session {} ready after {} ms in section {}; resuming mod frame work", reload_generation,
                 std::chrono::duration_cast<std::chrono::milliseconds>(now - reload_started).count(),
                 static_cast<int32_t>(section));
  } else if (!reload_wait_reported && now - reload_started >= std::chrono::seconds(60)) {
    reload_wait_reported = true;
    spdlog::warn("[Reload] session {} still waiting for readiness in section {}; game updates remain active",
                 reload_generation, static_cast<int32_t>(section));
  }
}

bool ContinueFrameDispatch() noexcept
{ return !reload_gate.suspended; }

// ScreenManager.Update is the mod's frame tick and runs in every hotkey mode: input, the settings file watch and
// each installed feature's frame work, then the shortcut dispatch. Skipping the game's Update swallows a key a
// shortcut used, so the game does not handle it as well.
void ScreenManager_Update_Hook(auto original, ScreenManager* _this)
{
  // An early demand for the shared anchor must not reload/replace Config while InstallFeatures still holds its
  // startup reference, or dispatch partially initialized services. The native game keeps its own Update.
  if (il2cpp::HookStateIndeterminate() || !FrameDispatchReady(features_owner.State(), frame_result.Installed())) {
    original(_this);
    return;
  }
  // A callback may cause nested native UI work. Do not recursively poll/reload/dispatch; each invocation still
  // reaches the game's original Update unless the outer shortcut dispatch deliberately consumes its input.
  static thread_local bool dispatching = false;
  if (dispatching) {
    original(_this);
    return;
  }
  struct DispatchScope {
    bool& active;
    ~DispatchScope()
    { active = false; }
  } scope{dispatching};
  dispatching = true;
  RunGuarded("Input", unity::Key::Poll);
  if (reload_gate.suspended) {
    // Preserve native Update even on the frame that completes readiness; mod work starts on the next frame.
    original(_this);
    RunGuarded("Reload", [&] { ResumeAfterReload(_this); });
    return;
  }
  if (reload_navigation_pending) {
    RunGuarded("Reload", [] {
      const auto section = Hub::CurrentSection();
      if (section == SectionID::Navigation_System || section == SectionID::Navigation_Galaxy) {
        reload_navigation_pending = false;
        spdlog::info("[Reload] session {} reached navigation section {}", reload_generation,
                     static_cast<int32_t>(section));
      }
    });
  }
  RunGuarded("ShortcutCapture", [] {
    // An inactive editor adds no engine queries. Held modifiers and popup keys must drain before gameplay resumes.
    if (!Shortcut::CaptureBlocksShortcuts())
      return;
    static int32_t capture_frame = -1;
    const auto     frame         = unity::Time::frameCount();
    if (frame < 0 || frame == capture_frame)
      return; // Repeated native updates in one input frame cannot advance the release boundary twice.
    capture_frame = frame;
    Shortcut::UpdateCapture(unity::Application::isFocused(), unity::Input::anyKey());
  });
  RunGuarded("Settings", Config::ReloadIfChanged);
  FrameServices().Dispatch(ContinueFrameDispatch);
  if (reload_gate.suspended) {
    original(_this);
    return;
  }
  bool handled = false;
  RunGuarded("Shortcuts", [&] { handled = HandleShortcuts(); });
  if (!handled)
    original(_this);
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
    spdlog::info("Initializing code hooks:");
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
