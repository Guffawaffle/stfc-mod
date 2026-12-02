#pragma once

#if _WIN32
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace mod_updates::windows
{
inline constexpr uint32_t kScienceProbeExitCode = 0x53544643;
struct Package {
  std::string tag, version, source_commit, sha256, profiles_revision;
};

// Empty when this module cannot be bound to version.dll beside the current prime.exe.
std::filesystem::path InstalledDll();

// Worker-thread only. Empty means success; otherwise the returned text describes the refusal.
// Creates and verifies its own exclusive candidate file; never changes the installed DLL or configuration.
std::string VerifyAndStage(std::string_view downloaded_bytes, const Package& package,
                           std::optional<Package> previous_package = {});

struct RecoveryInfo {
  // Empty when no signed, intact previous package is bound to this exact installation.
  std::string version, details, identity;
};

// Worker-thread only. Revalidates the installation, current payload and retained prior payload.
RecoveryInfo InspectRecovery();
// Copies a freshly verified prior payload through the normal stage/apply path, capturing this launch's context.
std::string StageRecovery(std::string_view expected_identity);

struct RecoveryEntryInfo {
  std::string shortcut, details;
};
// Worker-thread only. Retains this recovery host and creates the installation's local repair shortcut.
// Never changes the installed DLL, configuration, or running game sessions.
RecoveryEntryInfo PrepareRecoveryEntry();

// Worker-thread only. Starts the staged same-DLL helper; empty means its verified READY handshake completed.
// Never closes the game itself. The caller may request normal game shutdown only after this succeeds.
std::string ApplyStaged();
bool        Staged();
std::string StagedTag();

// Durable descriptor for a future reviewed after-exit owner; no path or command is accepted from the network.
std::filesystem::path StagedJournal();
} // namespace mod_updates::windows
#endif
