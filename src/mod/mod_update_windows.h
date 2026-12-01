#pragma once

#if _WIN32
#include <cstdint>
#include <filesystem>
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
std::string VerifyAndStage(std::string_view downloaded_bytes, const Package& package);

// Worker-thread only. Starts the staged same-DLL helper; empty means its verified READY handshake completed.
// Never closes the game itself. The caller may request normal game shutdown only after this succeeds.
std::string ApplyStaged();
bool        Staged();
std::string StagedTag();

// Durable descriptor for a future reviewed after-exit owner; no path or command is accepted from the network.
std::filesystem::path StagedJournal();
} // namespace mod_updates::windows
#endif
