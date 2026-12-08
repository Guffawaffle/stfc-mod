// Manual signed-package download study. Windows file ownership and signatures
// belong to its platform adapter; Mac updates belong to the existing launcher.
#include "background_task.h"
#include "mod_updates.h"
#include "release_package.h"
#include "settings/native_controls.h"
#include "settings/text_entry.h"
#include "version.h"

#include <cpr/cpr.h>
#include <spdlog/spdlog.h>

#include <chrono>
#include <future>
#include <stdexcept>

#if _WIN32
#include "mod_update_windows.h"
#endif

namespace mod_updates
{
std::string FetchReleaseBody(std::string url, size_t limit, bool asset_redirects)
{ return FetchReleaseBodyCancellable(std::move(url), limit, asset_redirects, {}); }

std::string FetchReleaseBodyCancellable(std::string url, size_t limit, bool asset_redirects,
                                        const std::function<bool()>& cancelled)
{
  for (int attempt = 0; attempt != 4; ++attempt) {
    if (cancelled && cancelled())
      throw std::runtime_error("Preparation cancelled; no sessions were closed.");
    if (asset_redirects && !UpdateDownloadUrl(url))
      throw std::runtime_error("The update redirect is not an approved HTTPS release host.");
    std::string  body;
    cpr::Session http;
    http.SetUrl(cpr::Url{url});
    http.SetUserAgent(asset_redirects ? "STFC Community Mod update science" : "STFC Community Mod update check");
    http.SetConnectTimeout(cpr::ConnectTimeout{asset_redirects ? 5000 : 3000});
    http.SetTimeout(cpr::Timeout{asset_redirects && limit > max_package_manifest_bytes ? 180000 : 8000});
    http.SetRedirect(cpr::Redirect{0, false});
    http.SetProgressCallback(
        cpr::ProgressCallback{[&](auto, auto, auto, auto, intptr_t) { return !cancelled || !cancelled(); }});
    http.SetWriteCallback(cpr::WriteCallback{[&](std::string_view chunk, intptr_t) {
      if ((cancelled && cancelled()) || chunk.size() > limit - body.size())
        return false;
      body.append(chunk);
      return true;
    }});
    const auto response = http.Get();
    if (cancelled && cancelled())
      throw std::runtime_error("Preparation cancelled; no sessions were closed.");
    if (response.error)
      throw std::runtime_error("The update download failed or exceeded its size limit. Try again.");
    if (response.status_code == 200)
      return body;
    if (asset_redirects
        && (response.status_code == 301 || response.status_code == 302 || response.status_code == 303
            || response.status_code == 307 || response.status_code == 308)) {
      const auto location = response.header.find("location");
      if (location == response.header.end() || location->second.size() > 16384)
        throw std::runtime_error("The release download has no valid redirect.");
      url = location->second;
      continue;
    }
    throw std::runtime_error("The release service did not return an update. Try again later.");
  }
  throw std::runtime_error("The release download redirected too many times.");
}

namespace
{
  enum class UpdateWork { Download, Restore, Install, Restart, Manage };

  struct DownloadState {
    std::future<std::string> pending;
    std::string              status;
    std::string              details;
    UpdateWork               operation = UpdateWork::Download;
    bool                     closing   = false;
#if _WIN32
    std::future<windows::RecoveryInfo>      inspection;
    windows::RecoveryInfo                   previous;
    bool                                    inspected = false;
    std::future<windows::RecoveryEntryInfo> entry_setup;
    std::future<std::string>                review_action;
    windows::RecoveryEntryInfo              entry;
    bool                                    entry_started = false;
#endif
  };

  DownloadState& Download()
  {
    static auto* state = new DownloadState;
    return *state;
  }

  void SetDownloadStatus(std::string status, std::string details = {})
  {
    auto& state   = Download();
    state.status  = std::move(status);
    state.details = std::move(details);
  }

  std::string FailureStatus(UpdateWork operation)
  {
    switch (operation) {
      case UpdateWork::Download:
        return "Download failed";
      case UpdateWork::Restore:
        return "Restore blocked";
      case UpdateWork::Install:
      case UpdateWork::Restart:
        return "Restart blocked";
      case UpdateWork::Manage:
        return "Maintenance blocked";
    }
    return "Update failed";
  }

  template <class Task> void StartWork(UpdateWork operation, std::string status, std::string details, Task work)
  {
    auto& state = Download();
    if (!UpdateFrameAvailable() || Downloading() || state.closing)
      return;
    SetDownloadStatus(std::move(status), std::move(details));
    try {
      auto result     = mod_tasks::RunBackground(std::move(work));
      state.operation = operation;
      state.pending   = std::move(result);
    } catch (const std::exception& error) {
      SetDownloadStatus(FailureStatus(operation), error.what());
    }
    mod_settings::native::RequestPageRefresh();
  }

#if _WIN32
  std::optional<windows::Package> PublishedPackage(std::string_view tag, Channel channel)
  {
    const auto manifest =
        FetchReleaseBody(std::string(package_release_root) + std::string(tag) + "/release-manifest.json",
                         max_package_manifest_bytes, true);
    const auto package = SelectReleaseAsset(manifest, tag, channel, "version.dll");
    if (!package)
      return {};
    return windows::Package{package->tag, package->version, package->source_commit, package->sha256,
                            package->profiles_revision};
  }

  std::string StageRelease(std::string tag, Channel channel, const std::optional<InstalledRelease>& installed)
  {
    const auto package = PublishedPackage(tag, channel);
    if (!package)
      throw std::runtime_error("The release metadata does not match this signed package/channel.");
    std::optional<windows::Package> previous;
    if (installed && installed->channel != Channel::Dev) {
      const auto display   = InstalledVersion();
      const auto delimiter = display.rfind(" · ");
      try {
        previous = PublishedPackage("v" + std::string(display.substr(0, delimiter)), installed->channel);
      } catch (
          const std::exception&) { /* The native adapter keeps a raw backup without offering unverified recovery. */
      }
    }
    const auto body =
        FetchReleaseBody(std::string(package_release_root) + tag + "/version.dll", max_windows_update_bytes, true);
    const auto error = windows::VerifyAndStage(body, *package, previous);
    if (!error.empty())
      throw std::runtime_error(error);
    return "Verified and staged · " + package->version;
  }

  void StartDownload(bool science)
  {
    if (!DownloadAvailable())
      return;
    const auto installed = IdentifyRelease(InstalledVersion());
    const auto channel   = science ? Channel::Release : SelectedChannel();
    StartWork(UpdateWork::Download, "Downloading…", "Downloading and verifying the signed mod package.",
              [science, channel, installed] {
                auto current = installed;
                if (science) {
                  const auto version = ParseReleaseTag("v" VER_FORK_VERSION_STR, Channel::Release);
                  if (!version)
                    throw std::runtime_error("This study has no comparable independent version.");
                  current = InstalledRelease{Channel::Release, *version};
                }
                if (!current || channel == Channel::Dev)
                  throw std::runtime_error("Only signed Release and Pre packages are supported by this study.");
                const auto index = FetchReleaseBody(
                    "https://raw.githubusercontent.com/Guffawaffle/stfc-mod/play/releases/update-index-v2.json",
                    max_index_bytes);
                const auto selected = CheckIndex(index, *current, channel);
                if (selected.status == CheckStatus::Failed || selected.tag.empty())
                  throw std::runtime_error("The release feed is unavailable or invalid.");
                const auto actual_channel = PublishedChannel(selected.tag);
                const auto target = actual_channel ? ParseReleaseTag(selected.tag, *actual_channel) : std::nullopt;
                if (!target || *target < current->version || (!science && *target == current->version))
                  throw std::runtime_error("No newer signed update is available on this channel.");
                return StageRelease(selected.tag, *actual_channel, installed);
              });
  }

  void InspectPrevious()
  {
    auto& state = Download();
    if (state.inspected || Downloading() || state.closing)
      return;
    try {
      state.inspection = mod_tasks::RunBackground([] { return windows::InspectRecovery(); });
    } catch (const std::exception& error) {
      state.inspected = true;
      state.previous  = {{}, error.what(), {}};
    }
  }

  void PrepareRecoveryEntry()
  {
    auto& state = Download();
    if (state.entry_started || state.closing || Downloading())
      return;
    state.entry_started = true;
    try {
      state.entry_setup = mod_tasks::RunBackground([] { return windows::PrepareRecoveryEntry(); });
    } catch (const std::exception& error) {
      state.entry = {{}, std::string("Recovery shortcut setup failed: ") + error.what()};
    }
  }
#endif
} // namespace

bool DownloadAvailable()
{
#if _WIN32
  return UpdateFrameAvailable() && !Downloading() && !Download().closing && !windows::Staged()
         && !windows::InstalledDll().empty();
#else
  return false;
#endif
}

bool Downloading()
{
  const auto& state = Download();
#if _WIN32
  return state.pending.valid() || state.inspection.valid() || state.entry_setup.valid();
#else
  return state.pending.valid();
#endif
}

std::string DownloadStatus()
{
#if _WIN32
  if (!UpdateFrameAvailable())
    return "Unavailable";
  if (Download().entry_setup.valid())
    return "Preparing recovery…";
  if (Download().inspection.valid())
    return "Checking…";
  return Download().status.empty() ? "Not downloaded" : Download().status;
#else
  return "Use Mod update in the Mac launcher.";
#endif
}

bool DownloadDetailsAvailable()
{ return UpdateFrameAvailable(); }

void ViewDownloadDetails()
{
  if (!DownloadDetailsAvailable())
    return;
  auto details = "Installed: " + std::string(InstalledVersion()) + "\n\n" + Status() + "\n" + DownloadStatus() + "\n\n"
                 + Download().details;
#if _WIN32
  details += "\n\nPrevious version:\n" + Download().previous.details + "\n\nRecovery outside the game:\n"
             + Download().entry.details;
  if (!Download().entry.shortcut.empty())
    details += "\n" + Download().entry.shortcut;
#endif
  mod_settings::OpenTextEntry({.title       = "Mod update details",
                               .value       = "",
                               .help        = std::move(details),
                               .commit      = [](std::string_view) { return true; },
                               .read_only   = true,
                               .apply_label = "Close"});
}

void DownloadUpdate()
{
#if _WIN32
  if (HasRelease())
    StartDownload(false);
#endif
}

void ResetDownloadSelection()
{
  // A prepared transaction remains immutable until its explicit install; channel
  // preferences apply to future downloads and never rewrite that transaction.
  if (!Downloading() && !InstallAvailable() && !Download().closing)
    SetDownloadStatus({});
}

void DownloadScienceRelease()
{
#if _WIN32
  StartDownload(true);
#endif
}

bool InstallAvailable()
{
#if _WIN32
  return UpdateFrameAvailable() && !Downloading() && !Download().closing && windows::Staged();
#else
  return false;
#endif
}

void ConfirmInstall()
{
#if _WIN32
  if (!InstallAvailable())
    return;
  const auto tag = windows::StagedTag();
  mod_settings::OpenTextEntry(
      {.title = "Install mod update",
       .value = "",
       .help  = "Install " + tag
                + ". If only this ordinary game is running and automatic reopening is supported, "
                  "no further session review is needed. "
                  "Otherwise Profiles will ask you to review the running sessions before anything closes. "
                  "A recovery copy will be kept.",
       .commit =
           [tag](std::string_view) {
             if (!InstallAvailable() || windows::StagedTag() != tag)
               return false;
             StartWork(UpdateWork::Install, "Preparing…",
                       "Checking running sessions. Only a lone ordinary game can restart without a session review.",
                       [] { return windows::ApplyStaged(); });
             return Download().pending.valid();
           },
       .read_only   = true,
       .apply_label = "Restart"});
#endif
}

void RestartAllSessions()
{
#if _WIN32
  StartWork(UpdateWork::Restart, "Opening sessions…", "Review the running sessions in Profiles before restarting.",
            [] { return windows::OpenSessionRestart(); });
#endif
}

void ManageInstallation()
{
#if _WIN32
  StartWork(UpdateWork::Manage, "Opening update & repair…", "Opening the external maintenance window.", [] {
    const auto error = windows::OpenMaintenance();
    if (!error.empty())
      throw std::runtime_error(error);
    return std::string("Update & repair opened. Your games remain running until you confirm a session review.");
  });
#endif
}

std::string PreviousVersion()
{
#if _WIN32
  return Download().previous.version;
#else
  return {};
#endif
}

std::string PreviousVersionStatus()
{
#if _WIN32
  if (Download().inspection.valid())
    return "Checking…";
  return PreviousVersion().empty() ? "No verified backup" : PreviousVersion();
#else
  return "Use the launcher";
#endif
}

bool RestoreAvailable()
{
#if _WIN32
  return DownloadAvailable() && !Download().previous.version.empty() && !Download().previous.identity.empty();
#else
  return false;
#endif
}

void ConfirmRestore()
{
#if _WIN32
  if (!RestoreAvailable())
    return;
  const auto previous = Download().previous;
  mod_settings::OpenTextEntry(
      {.title = "Restore previous version",
       .value = "",
       .help  = "Prepare the verified previous version " + previous.version
                + ". Your current profile and settings will be kept. Choose Restart afterward to install it. "
                  "An older version may not have these update controls.",
       .commit =
           [previous](std::string_view) {
             if (!RestoreAvailable() || Download().previous.identity != previous.identity)
               return false;
             StartWork(UpdateWork::Restore, "Preparing…", "Verifying the retained previous version.", [previous] {
               const auto error = windows::StageRecovery(previous.identity);
               if (!error.empty())
                 throw std::runtime_error(error);
               return "Verified previous version · " + previous.version;
             });
             return Download().pending.valid();
           },
       .read_only   = true,
       .apply_label = "Prepare"});
#endif
}

namespace
{
  PrimaryUpdateDecision CurrentPrimaryUpdate()
  {
    if (!UpdateFrameAvailable())
      return DecidePrimaryUpdate({});
    const auto&        download = Download();
    PrimaryUpdateState state;
    state.frame_available = true;
    state.closing         = download.closing;
    state.working         = Downloading();
#if _WIN32
    state.review_pending = windows::ReviewPending();
#endif
    state.checking = Checking();
#if _WIN32
    state.windows = true;
#endif
    state.staged            = InstallAvailable();
    state.has_release       = HasRelease();
    state.published         = IdentifyRelease(InstalledVersion()).has_value();
    state.can_download      = DownloadAvailable();
    state.can_check         = Available();
    state.channel           = SelectedChannel();
    state.installed         = InstalledVersion();
    state.available_version = AvailableVersion();
    state.operation_status  = state.working ? DownloadStatus() : download.status;
    state.check_status      = Status();
    return DecidePrimaryUpdate(state);
  }
} // namespace

mod_settings::ActionSetting::Presentation PrimaryUpdateAction()
{ return CurrentPrimaryUpdate().presentation; }

void RunPrimaryUpdateAction()
{
  const auto decision = CurrentPrimaryUpdate();
  if (!decision.presentation.actionable())
    return;
  switch (decision.command) {
    case PrimaryUpdateCommand::ShowReview:
#if _WIN32
      if (!Download().review_action.valid())
        Download().review_action = mod_tasks::RunBackground([] { return windows::ShowUpdateReview(); });
#endif
      return;
    case PrimaryUpdateCommand::Restart:
      return ConfirmInstall();
    case PrimaryUpdateCommand::Download:
      return DownloadUpdate();
    case PrimaryUpdateCommand::CurrentRelease:
      return DownloadScienceRelease();
    case PrimaryUpdateCommand::ViewRelease:
      return ViewRelease();
    case PrimaryUpdateCommand::Check:
      SetDownloadStatus({});
      return CheckNow();
    case PrimaryUpdateCommand::None:
      return;
  }
}

void DownloadFrame()
{
  auto& state = Download();
#if _WIN32
  static bool review_was_pending = false;
  const bool  review_pending     = windows::ReviewPending();
  if (review_pending != review_was_pending) {
    review_was_pending = review_pending;
    mod_settings::native::RequestPageRefresh();
  }
  if (state.review_action.valid()
      && state.review_action.wait_for(std::chrono::seconds{0}) == std::future_status::ready) {
    try {
      const auto error = state.review_action.get();
      if (!error.empty()) {
        state.details = error;
        spdlog::warn("[ModUpdates] {}", error);
      }
    } catch (const std::exception& error) {
      state.details = error.what();
    }
    mod_settings::native::RequestPageRefresh();
  }
  if (state.closing && !windows::HandoffRunning()) {
    state.closing = false;
    SetDownloadStatus(
        "Restart incomplete",
        "The session window closed while this game remained running. Review the sessions before trying again.");
    mod_settings::native::RequestPageRefresh();
  }
  if (state.entry_setup.valid() && state.entry_setup.wait_for(std::chrono::seconds{0}) == std::future_status::ready) {
    try {
      state.entry = state.entry_setup.get();
    } catch (const std::exception& error) {
      state.entry = {{}, std::string("Recovery shortcut setup failed: ") + error.what()};
    } catch (...) {
      state.entry = {{}, "Recovery shortcut setup failed. Download a signed release manually if needed."};
    }
    if (state.entry.shortcut.empty())
      spdlog::warn("[ModUpdates] {}", state.entry.details);
    else
      spdlog::info("[ModUpdates] Recovery shortcut ready: {}", state.entry.shortcut);
    if (!state.entry.profiles_shortcut.empty())
      spdlog::info("[ModUpdates] Profiles shortcut ready: {}", state.entry.profiles_shortcut);
    else
      spdlog::warn("[ModUpdates] {}", state.entry.details);
    mod_settings::native::RequestPageRefresh();
  }
  if (state.inspection.valid() && state.inspection.wait_for(std::chrono::seconds{0}) == std::future_status::ready) {
    try {
      state.previous = state.inspection.get();
    } catch (const std::exception& error) {
      state.previous = {{}, error.what(), {}};
    } catch (...) {
      state.previous = {{}, "Previous version could not be verified.", {}};
    }
    state.inspected = true;
    mod_settings::native::RequestPageRefresh();
  }
  PrepareRecoveryEntry();
  InspectPrevious();
#endif
  if (!state.pending.valid() || state.pending.wait_for(std::chrono::seconds{0}) != std::future_status::ready)
    return;
  try {
    auto completed = state.pending.get();
#if _WIN32
    if (state.operation == UpdateWork::Install) {
      if (completed.empty()) {
        state.closing = true;
        SetDownloadStatus("Restarting…");
        spdlog::info("[ModUpdates] Session controller accepted custody; waiting for normal game shutdown");
        return;
      }
      SetDownloadStatus("Restart blocked", std::move(completed));
      spdlog::warn("[ModUpdates] {}", state.details);
    } else if (state.operation == UpdateWork::Restart && !completed.empty()) {
      SetDownloadStatus("Restart blocked", std::move(completed));
      spdlog::warn("[ModUpdates] {}", state.details);
    } else {
      SetDownloadStatus("Ready", std::move(completed));
      spdlog::info("[ModUpdates] {}", state.details);
    }
#else
    SetDownloadStatus("Download complete", std::move(completed));
#endif
  } catch (const std::exception& error) {
    SetDownloadStatus(FailureStatus(state.operation), error.what());
    spdlog::warn("[ModUpdates] {}: {}", state.status, state.details);
  } catch (...) {
    SetDownloadStatus(FailureStatus(state.operation), "Update preparation failed. The installed mod is unchanged.");
  }
#if _WIN32
  if (state.operation == UpdateWork::Restore && !windows::Staged())
    state.inspected = false;
#endif
  mod_settings::native::RequestPageRefresh();
}
} // namespace mod_updates
