// Manual signed-package download study. Windows file ownership and signatures
// belong to its platform adapter; Mac updates belong to the existing launcher.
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
#include <thread>

#if _WIN32
#include "mod_update_windows.h"
#include "runtime_config.h"
#endif

namespace mod_updates
{
std::string FetchReleaseBody(std::string url, size_t limit, bool asset_redirects)
{
  for (int attempt = 0; attempt != 4; ++attempt) {
    if (asset_redirects && !UpdateDownloadUrl(url))
      throw std::runtime_error("The update redirect is not an approved HTTPS release host.");
    std::string  body;
    cpr::Session http;
    http.SetUrl(cpr::Url{url});
    http.SetUserAgent(asset_redirects ? "STFC Community Mod update science" : "STFC Community Mod update check");
    http.SetConnectTimeout(cpr::ConnectTimeout{asset_redirects ? 5000 : 3000});
    http.SetTimeout(cpr::Timeout{asset_redirects ? 180000 : 8000});
    http.SetRedirect(cpr::Redirect{0, false});
    http.SetWriteCallback(cpr::WriteCallback{[&](std::string_view chunk, intptr_t) {
      if (chunk.size() > limit - body.size())
        return false;
      body.append(chunk);
      return true;
    }});
    const auto response = http.Get();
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
  struct DownloadState {
    std::future<std::string> pending;
    std::string              status;
    bool                     close_when_ready = false;
  };

  DownloadState& Download()
  {
    static auto* state = new DownloadState;
    return *state;
  }

#if _WIN32
  std::string StageRelease(std::string tag, Channel channel)
  {
    const auto manifest = FetchReleaseBody(std::string(package_release_root) + tag + "/release-manifest.json",
                                           max_package_manifest_bytes, true);
    const auto package  = SelectReleaseAsset(manifest, tag, channel, "version.dll");
    if (!package)
      throw std::runtime_error("The release metadata does not match this signed package/channel.");
    const auto body  = FetchReleaseBody(package->Url(), max_windows_update_bytes, true);
    const auto error = windows::VerifyAndStage(
        body, {package->tag, package->version, package->source_commit, package->sha256, package->profiles_revision});
    if (!error.empty())
      throw std::runtime_error(error);
    return "Verified and staged · " + package->version;
  }

  void StartDownload(bool science)
  {
    if (!DownloadAvailable())
      return;
    const auto installed = IdentifyRelease(InstalledVersion());
    const auto channel   = science ? Channel::Release : installed ? installed->channel : Channel::Release;
    auto&      state     = Download();
    state.status         = "Downloading and verifying…";
    try {
      std::packaged_task<std::string()> task([science, channel, installed] {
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
        const auto selected = CheckIndex(index, *current);
        if (selected.status == CheckStatus::Failed || selected.tag.empty())
          throw std::runtime_error("The release feed is unavailable or invalid.");
        const auto target = ParseReleaseTag(selected.tag, channel);
        if (!target || *target < current->version || (!science && *target == current->version))
          throw std::runtime_error("No newer signed update is available on this channel.");
        return StageRelease(selected.tag, channel);
      });
      auto                              result = task.get_future();
      std::thread(std::move(task)).detach();
      state.pending = std::move(result);
    } catch (const std::exception& error) {
      state.status = error.what();
    }
    mod_settings::native::RequestPageRefresh();
  }
#endif
} // namespace

bool DownloadAvailable()
{
#if _WIN32
  return UpdateFrameAvailable() && !Downloading() && !windows::InstalledDll().empty();
#else
  return false;
#endif
}

bool Downloading()
{ return Download().pending.valid(); }

std::string DownloadStatus()
{
#if _WIN32
  if (!UpdateFrameAvailable())
    return "Update controls are unavailable on this client.";
  return Download().status;
#else
  return "Use Mod update in the Mac launcher.";
#endif
}

void DownloadUpdate()
{
#if _WIN32
  if (HasRelease())
    StartDownload(false);
#endif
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
  return UpdateFrameAvailable() && !Downloading() && windows::Staged();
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
                + ". The game will close and relaunch with the same profile. "
          "A recovery copy will be kept. Other sessions using this installation must be closed.",
       .commit =
           [tag](std::string_view) {
             if (!InstallAvailable() || windows::StagedTag() != tag)
               return false;
             auto& state = Download();
             try {
               std::packaged_task<std::string()> task([] { return windows::ApplyStaged(); });
               auto                              result = task.get_future();
               std::thread(std::move(task)).detach();
               state.pending          = std::move(result);
               state.close_when_ready = true;
               state.status           = "Preparing restart…";
             } catch (const std::exception& error) {
               state.status = error.what();
               return false;
             }
             mod_settings::native::RequestPageRefresh();
             return true;
           },
       .read_only   = true,
       .apply_label = "Restart and install"});
#endif
}

void DownloadFrame()
{
  auto& state = Download();
  if (!state.pending.valid() || state.pending.wait_for(std::chrono::seconds{0}) != std::future_status::ready)
    return;
  try {
    state.status = state.pending.get();
#if _WIN32
    if (state.close_when_ready && state.status.empty()) {
      state.status = "Update ready. Closing the game…";
      spdlog::info("[ModUpdates] Signed update host is ready; closing this session for installation");
      runtime_config::ForceClose();
      return;
    }
#endif
    spdlog::info("[ModUpdates] {}", state.status);
  } catch (const std::exception& error) {
    state.status = error.what();
    spdlog::warn("[ModUpdates] Download refused: {}", state.status);
  } catch (...) {
    state.status = "Update preparation failed. The installed mod is unchanged.";
  }
  state.close_when_ready = false;
  mod_settings::native::RequestPageRefresh();
}
} // namespace mod_updates
