// Manual signed-package download study. Windows file ownership and signatures
// belong to its platform adapter; Mac updates belong to the existing launcher.
#include "background_task.h"
#include "mod_updates.h"
#include "release_package.h"
#include "release_publication.h"
#include "settings/native_controls.h"
#include "settings/text_entry.h"
#include "version.h"
#include "wine_compat.h"

#include <cpr/cpr.h>
#include <spdlog/spdlog.h>

#include <atomic>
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
  std::optional<std::string> FetchPublication(std::string_view tag, Channel channel,
                                              const std::function<bool()>& cancelled = {})
  {
    constexpr auto root = "https://api.github.com/repos/Guffawaffle/stfc-mod/releases/tags/";
    try {
      return ReadReleasePublication(
          FetchReleaseBodyCancellable(root + std::string(tag), max_release_publication_bytes, false, cancelled),
          tag, channel);
    } catch (const std::exception&) {
      return std::optional<std::string>{};
    }
  }
} // namespace

CheckResult FetchUpdateRecommendation(const InstalledRelease& installed, Channel subscription,
                                      const std::function<bool()>& cancelled)
{
  const auto index = FetchReleaseBodyCancellable(std::string(update_index_url), max_index_bytes, false, cancelled);
  if (subscription == Channel::Dev)
    return CheckIndex(index, installed, subscription);
  return CheckPublishedIndex(index, installed, subscription, [&](std::string_view tag, Channel channel) {
    return FetchPublication(tag, channel, cancelled);
  });
}

namespace
{
  enum class UpdateWork { Download, Restore, Install, Restart, Manage };

  struct UpdateOfferUnverified : std::runtime_error {
    uint64_t generation;
    explicit UpdateOfferUnverified(uint64_t offered_generation)
        : std::runtime_error("The offered release could not be verified. Check for updates again.")
        , generation(offered_generation)
    {
    }
  };

  struct UpdateResult {
    std::string details;
    UpdateResult(std::string text)
        : details(std::move(text))
    {
    }
#if _WIN32
    windows::ReviewOutcome review = windows::ReviewOutcome::Failed;
    UpdateResult(windows::ApplyResult result)
        : details(std::move(result.details))
        , review(result.outcome)
    {
    }
#endif
  };

  struct DownloadState {
    std::future<UpdateResult> pending;
    std::string              status;
    std::string              details;
    UpdateWork               operation = UpdateWork::Download;
    bool                     closing   = false;
    bool                      download_failed = false;
#if _WIN32
    std::future<windows::RecoveryInfo>      inspection;
    windows::RecoveryInfo                   previous;
    bool                                    inspected = false;
    std::future<windows::RecoveryEntryInfo> entry_setup;
    std::future<std::string>                review_action;
    windows::RecoveryEntryInfo              entry;
    bool                                    entry_started = false;
    std::atomic<bool>                       verifying_download = false;
    bool                                    existing_review = false, reveal_failed = false;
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
    state.download_failed = false;
  }

  std::string FailureStatus(UpdateWork operation)
  {
    switch (operation) {
      case UpdateWork::Download:
        return "Couldn’t download update";
      case UpdateWork::Restore:
        return "Restore blocked";
      case UpdateWork::Install:
        return "Couldn’t open update window";
      case UpdateWork::Restart:
        return "Couldn’t open restart window";
      case UpdateWork::Manage:
        return "Maintenance blocked";
    }
    return "Update failed";
  }

  template <class Task> void StartWork(UpdateWork operation, std::string status, std::string details, Task work)
  {
    auto& state = Download();
    if (wine_compat::Detected() || !UpdateFrameAvailable() || Downloading() || state.closing)
      return;
#if _WIN32
    if (state.review_action.valid())
      return;
#endif
    SetDownloadStatus(std::move(status), std::move(details));
#if _WIN32
    state.existing_review = state.reveal_failed = false;
#endif
    try {
      auto result     = mod_tasks::RunBackground([work = std::move(work)]() mutable -> UpdateResult { return work(); });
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
      try {
        previous = PublishedPackage(installed->tag, installed->channel);
      } catch (
          const std::exception&) { /* The native adapter keeps a raw backup without offering unverified recovery. */
      }
    }
    const auto body =
        FetchReleaseBody(std::string(package_release_root) + tag + "/version.dll", max_windows_update_bytes, true);
    Download().verifying_download = true;
    const auto error = windows::VerifyAndStage(body, *package, previous);
    if (!error.empty())
      throw std::runtime_error(error);
    return "Verified and staged · " + package->version;
  }

  void StartDownload(std::optional<std::string> offered_tag)
  {
    if (!DownloadAvailable())
      return;
    Download().verifying_download = false;
    const auto display   = InstalledVersion();
    const auto installed = IdentifyRelease(display);
    if (offered_tag.has_value() != installed.has_value())
      return;
    const auto channel    = installed ? SelectedChannel() : LocalDownloadChannel(display, SelectedChannel());
    const auto generation = ReleaseGeneration();
    StartWork(UpdateWork::Download, "Downloading…", "Downloading and verifying the signed mod package.",
              [offered_tag = std::move(offered_tag), channel, generation, installed] {
                if (offered_tag) {
                  const auto verified =
                      VerifyPublishedOffer(*offered_tag, *installed, channel, [](std::string_view tag, Channel track) {
                        return FetchPublication(tag, track);
                      });
                  if (!verified)
                    throw UpdateOfferUnverified(generation);
                  return StageRelease(*offered_tag, *verified, installed);
                }

                const auto selected = CheckLocalIndex(FetchReleaseBody(std::string(update_index_url), max_index_bytes),
                                                      VER_FORK_VERSION_STR, channel);
                if (selected.status == CheckStatus::Current)
                  return std::string("No signed update matches this build or a newer version on this channel.");
                if (selected.status != CheckStatus::Available)
                  throw std::runtime_error("The release feed is unavailable or invalid.");
                const auto actual_channel = PublishedChannel(selected.tag);
                if (!actual_channel)
                  throw std::runtime_error("The selected update is not a signed release or preview.");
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
  return !wine_compat::Detected() && UpdateFrameAvailable() && !Downloading() && !Download().closing
         && !windows::Staged() && !windows::InstalledDll().empty();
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
  if (wine_compat::Detected())
    return "Wine detected. Profiles are disabled. Install updates manually from the release page.";
  if (Download().entry_setup.valid())
    return "Preparing recovery…";
  if (Download().inspection.valid())
    return "Checking…";
  if (Download().pending.valid() && Download().operation == UpdateWork::Download && Download().verifying_download)
    return "Checking download…";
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
  if (!wine_compat::Detected()) {
    details += "\n\nPrevious version:\n" + Download().previous.details + "\n\nRecovery outside the game:\n"
               + Download().entry.details;
    if (!Download().entry.shortcut.empty())
      details += "\n" + Download().entry.shortcut;
  }
#endif
  mod_settings::OpenTextEntry({.title       = "Details for support",
                               .value       = "",
                               .help        = std::move(details),
                               .commit      = [](std::string_view) { return true; },
                               .read_only   = true,
                               .apply_label = "Close"});
}

void DownloadUpdate()
{
#if _WIN32
  auto tag = AvailableTag();
  if (!tag.empty())
    StartDownload(std::move(tag));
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
  StartDownload(std::nullopt);
#endif
}

bool InstallAvailable()
{
#if _WIN32
  return !wine_compat::Detected() && UpdateFrameAvailable() && !Downloading() && !Download().closing
         && windows::Staged();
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
  const auto version = tag.starts_with('v') ? tag.substr(1) : tag;
  mod_settings::OpenTextEntry({.title = "Install " + version,
                               .value = "",
                               .help  = "The game will close during installation. If several games are open, "
                                        "STFC Profiles will show you which ones will close.",
                               .commit =
                                   [tag](std::string_view) {
                                     if (!InstallAvailable() || windows::StagedTag() != tag)
                                       return false;
                                     StartWork(UpdateWork::Install, "Checking running games…",
                                               "Looking for the game sessions to update.",
                                               [] { return windows::ApplyStaged(); });
                                     return Download().pending.valid();
                                   },
                               .read_only   = true,
                               .apply_label = "Continue"});
#endif
}

void RestartAllSessions()
{
#if _WIN32
  StartWork(UpdateWork::Restart, "Opening the restart window…", "See which games will close in STFC Profiles.",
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
    return std::string("Update & repair is open in STFC Profiles.");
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
       .help  = "Get version " + previous.version + " ready from the backup on this PC. Then choose Install update.",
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
    state.windows     = true;
    state.manual_only = wine_compat::Detected();
    if (!state.manual_only) {
      state.review_pending  = windows::ReviewPending();
      state.existing_review = download.existing_review;
      state.reveal_failed   = download.reveal_failed;
      state.staged_version  = windows::StagedTag();
      if (state.staged_version.starts_with('v'))
        state.staged_version.erase(0, 1);
    }
#endif
    state.checking          = Checking();
    state.staged            = InstallAvailable();
    state.has_release       = HasRelease();
    state.published         = IdentifyRelease(InstalledVersion()).has_value();
    state.can_download      = DownloadAvailable();
    state.can_check         = Available();
    state.download_failed   = download.download_failed;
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
      if (!Download().review_action.valid()) {
        const auto existing      = Download().existing_review && !windows::ReviewPending();
        Download().review_action = mod_tasks::RunBackground([existing] { return windows::ShowUpdateReview(existing); });
      }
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
  // Recovery setup also opens Profiles leases and writes launcher shortcuts on ordinary game launches.
  if (wine_compat::Detected())
    return;
  auto& state = Download();
#if _WIN32
  static bool review_was_pending = false;
  const bool  review_pending     = windows::ReviewPending();
  if (review_pending != review_was_pending) {
    review_was_pending = review_pending;
    state.reveal_failed = false;
    mod_settings::native::RequestPageRefresh();
  }
  if (state.review_action.valid()
      && state.review_action.wait_for(std::chrono::seconds{0}) == std::future_status::ready) {
    try {
      const auto error = state.review_action.get();
      state.reveal_failed = !error.empty();
      if (state.reveal_failed) {
        state.existing_review = false;
        state.status          = "Look for the update window on the taskbar";
        state.details = error;
        spdlog::warn("[ModUpdates] {}", error);
      }
    } catch (const std::exception& error) {
      state.reveal_failed   = true;
      state.existing_review = false;
      state.status          = "Couldn’t show the update window";
      state.details = error.what();
    }
    mod_settings::native::RequestPageRefresh();
  }
  if (state.closing && !windows::HandoffRunning()) {
    state.closing = false;
    SetDownloadStatus(
        "Restart didn’t finish",
        "Open STFC Profiles → Mod to check which version is installed and which games still need to reopen.");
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
      using Outcome = windows::ReviewOutcome;
      switch (completed.review) {
        case Outcome::Accepted:
          state.closing = true;
          SetDownloadStatus("Restarting…");
          spdlog::info("[ModUpdates] Session controller accepted custody; waiting for normal game shutdown");
          mod_settings::native::RequestPageRefresh();
          return;
        case Outcome::Existing:
          state.existing_review = true;
          SetDownloadStatus("Another window is open", "Finish or close that window before installing this update.");
          break;
        case Outcome::Cancelled:
          SetDownloadStatus("Update cancelled", "The download is ready. Choose Install update to try again.");
          break;
        case Outcome::Unconfirmed:
          SetDownloadStatus("Update still ready", "Check the taskbar for the update window or choose Install update.");
          break;
        default:
          SetDownloadStatus("Update didn’t start", "Open STFC Profiles → Mod to try again."
                                                       + (completed.details.empty() ? "" : "\n\n" + completed.details));
          break;
      }
      spdlog::warn("[ModUpdates] {}", state.details);
    } else if (state.operation == UpdateWork::Download && !windows::Staged()) {
      SetDownloadStatus("No matching update", std::move(completed.details));
      spdlog::info("[ModUpdates] {}", state.details);
    } else if (state.operation == UpdateWork::Restart && !completed.details.empty()) {
      SetDownloadStatus("Couldn’t open restart window", std::move(completed.details));
      spdlog::warn("[ModUpdates] {}", state.details);
    } else {
      SetDownloadStatus(state.operation == UpdateWork::Download ? "Ready to install" : "Ready",
                        std::move(completed.details));
      spdlog::info("[ModUpdates] {}", state.details);
    }
#else
    SetDownloadStatus("Download complete", std::move(completed.details));
#endif
  } catch (const UpdateOfferUnverified& error) {
    if (InvalidateUpdateOffer(error.generation))
      SetDownloadStatus("Update offer could not be verified", error.what());
    else
      SetDownloadStatus({});
  } catch (const std::exception& error) {
    SetDownloadStatus(
#if _WIN32
        state.operation == UpdateWork::Download && state.verifying_download ? "Couldn’t check the download" :
#endif
                                                                            FailureStatus(state.operation),
        error.what());
    state.download_failed = state.operation == UpdateWork::Download;
    spdlog::warn("[ModUpdates] {}: {}", state.status, state.details);
  } catch (...) {
    SetDownloadStatus(FailureStatus(state.operation), "Update preparation failed. The installed mod is unchanged.");
    state.download_failed = state.operation == UpdateWork::Download;
  }
#if _WIN32
  if (state.operation == UpdateWork::Restore && !windows::Staged())
    state.inspected = false;
#endif
  mod_settings::native::RequestPageRefresh();
}
} // namespace mod_updates
