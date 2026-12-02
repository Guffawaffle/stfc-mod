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
void             ResetDownloadSelection();
void             Prepare();
bool             Available();
bool             UpdateFrameAvailable();
bool             Checking();
void             CheckNow();
std::string_view InstalledVersion();
std::string      Status();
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
void                                      DownloadFrame();
mod_settings::ActionSetting::Presentation PrimaryUpdateAction();
void                                      RunPrimaryUpdateAction();
std::string                               PreviousVersion();
std::string                               PreviousVersionStatus();
bool                                      RestoreAvailable();
void                                      ConfirmRestore();
bool                                      Ignored();
bool                                      IgnoreAvailable();
uint64_t                                  ReleaseGeneration();
bool                                      SetIgnored(bool value, uint64_t generation);
mod_settings::SaveStatus                  IgnoreSaveStatus();
} // namespace mod_updates
