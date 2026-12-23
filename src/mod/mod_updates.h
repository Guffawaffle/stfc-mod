#pragma once

// Game-thread interface for the downstream release check. Network and cadence state live on the worker.
#include "mod_update_channel.h"
#include "settings/action_setting.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace mod_updates
{
Channel          SelectedChannel();
bool             ChannelSelectionAvailable();
void             ChannelPreferenceChanged();
#if __APPLE__
bool             SetPreReleaseUpdatesMac(bool enabled);
#endif
void             ResetDownloadSelection();
void             Prepare();
bool             Available();
bool             UpdateFrameAvailable();
bool             Checking();
void             CheckNow();
std::string_view InstalledVersion();
std::string      Status();
std::string      AvailableTag();
std::string      AvailableVersion();
bool             InvalidateUpdateOffer(uint64_t generation);
bool             HasRelease();
void             ViewRelease();
// Manual science study. Download never changes the installed mod or closes the game.
bool                                      DownloadAvailable();
bool                                      Downloading();
std::string                               DownloadStatus();
bool                                      DownloadDetailsAvailable();
void                                      ViewDownloadDetails();
void                                      DownloadUpdate();
void                                      DownloadScienceRelease();
bool                                      InstallAvailable();
void                                      ConfirmInstall();
void                                      RestartAllSessions();
void                                      ManageInstallation();
void                                      DownloadFrame();
mod_settings::ActionSetting::Presentation PrimaryUpdateAction();
void                                      RunPrimaryUpdateAction();
enum class PrimaryUpdateCommand { None, Check, Download, CurrentRelease, Restart, ViewRelease, ShowReview };
struct PrimaryUpdateState {
  bool        frame_available = false, closing = false, working = false, checking = false, review_pending = false;
  bool        windows = false, staged = false, has_release = false, published = true;
  bool        can_download = false, can_check = false, existing_review = false, reveal_failed = false;
  bool        download_failed = false, manual_only = false;
  Channel     channel = Channel::Release;
  std::string installed, available_version, staged_version, operation_status, check_status;
};
struct PrimaryUpdateDecision {
  PrimaryUpdateCommand                      command;
  mod_settings::ActionSetting::Presentation presentation;
};
// One decision owns both the offered command and its execution route.
inline PrimaryUpdateDecision DecidePrimaryUpdate(const PrimaryUpdateState& state)
{
  using Command        = PrimaryUpdateCommand;
  const auto installed = state.installed.substr(0, state.installed.find(" · "));
  const auto value     = [&](const std::string& status, const std::string& target = {}) {
    return installed + (target.empty() ? "" : " → " + target) + " · " + status;
  };
  if (!state.frame_available)
    return {Command::None, {"Mod update", "", "Unavailable", false}};
  if (state.closing)
    return {Command::None, {"Mod update", "", value("Restarting…"), false}};
  if (state.review_pending)
    return {Command::ShowReview,
            {"Mod update", "Show update window",
             value(state.reveal_failed ? "Check the taskbar" : "Waiting for you to confirm", state.staged_version),
             true}};
  if (state.existing_review)
    return {Command::ShowReview, {"Mod update", "Show open window", value("Another window is open"), true}};
  if (state.working)
    return {Command::None, {"Mod update", "", value(state.operation_status), false}};
  if (state.checking)
    return {Command::None, {"Mod update", "Check", value("Checking…"), false}};
  if (state.windows && !state.manual_only && state.staged)
    return {Command::Restart,
            {"Mod update", "Install update",
             value(state.operation_status.empty() ? "Ready to install" : state.operation_status, state.staged_version),
             true}};
  if (!state.download_failed && state.check_status.starts_with("Couldn’t check"))
    return {Command::Check, {"Mod update", "Check again", value("Couldn’t check for updates"), state.can_check}};
  if (state.has_release) {
    if (state.windows && !state.manual_only && state.channel != Channel::Dev)
      return {Command::Download,
              {"Mod update", state.download_failed ? "Try again" : "Download",
               value(state.download_failed ? state.operation_status : "Update available", state.available_version),
               state.can_download}};
    return {Command::ViewRelease,
            {state.windows ? "Mod update · manual install" : "Mod update · use Mac launcher", "View release",
             state.available_version, state.can_check}};
  }
  if (state.windows && !state.manual_only && !state.published) {
    const auto preview = LocalDownloadChannel(state.installed, state.channel) == Channel::Pre;
    return {Command::CurrentRelease,
            {"Mod update", "Download",
             value(state.operation_status.empty() ? (preview ? "Release or Pre" : "Current Release")
                                                  : state.operation_status),
             state.can_download}};
  }
  const auto summary = !state.operation_status.empty()                    ? state.operation_status
                       : state.check_status == "Up to date"               ? std::string("Current")
                       : state.check_status.starts_with("Couldn’t check") ? std::string("Check failed")
                       : state.check_status.empty()                       ? std::string("Ready")
                                                                          : state.check_status;
  return {Command::Check, {"Mod update", "Check", value(summary), state.can_check}};
}
std::string              PreviousVersion();
std::string              PreviousVersionStatus();
bool                     RestoreAvailable();
void                     ConfirmRestore();
bool                     Ignored();
bool                     IgnoreAvailable();
uint64_t                 ReleaseGeneration();
bool                     SetIgnored(bool value, uint64_t generation);
mod_settings::SaveStatus IgnoreSaveStatus();
} // namespace mod_updates
