#pragma once

// Game-thread interface for the downstream release check. Network and cadence state live on the worker.
#include "settings/setting_metadata.h"
#include <cstdint>
#include <string>
#include <string_view>

namespace mod_updates
{
void                     Prepare();
bool                     Available();
bool                     UpdateFrameAvailable();
bool                     Checking();
void                     CheckNow();
std::string_view         InstalledVersion();
std::string              Status();
bool                     HasRelease();
void                     ViewRelease();
// Manual science study. Download never changes the installed mod or closes the game.
bool                     DownloadAvailable();
bool                     Downloading();
std::string              DownloadStatus();
bool                     DownloadDetailsAvailable();
void                     ViewDownloadDetails();
void                     DownloadUpdate();
void                     DownloadScienceRelease();
bool                     InstallAvailable();
void                     ConfirmInstall();
void                     DownloadFrame();
bool                     Ignored();
bool                     IgnoreAvailable();
uint64_t                 ReleaseGeneration();
bool                     SetIgnored(bool value, uint64_t generation);
mod_settings::SaveStatus IgnoreSaveStatus();
} // namespace mod_updates
