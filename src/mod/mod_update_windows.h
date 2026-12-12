#pragma once

#if _WIN32
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#if STFC_PROFILES_HOST
namespace stfc::profiles
{
struct WindowsMaintenancePanelOptions;
}
#endif

namespace mod_updates::windows
{
inline constexpr uint32_t kScienceProbeExitCode = 0x53544643;
struct Package {
  std::string tag, version, source_commit, sha256, profiles_revision;
};

// Observation describes current disk state. A recovery receipt is optional
// history and never substitutes for rechecking files under the install lease.
struct InstallationObservation {
  std::string state, version, sha256, details;
  bool        signed_publisher = false, restore_available = false;
  std::string restore_identity, restore_version;
  // Display provenance only; this never establishes a trusted package.
  bool local_test_build = false;
};

// External entry points bind the loaded installed or retained worker to one
// physical game installation. They accept no network-supplied paths or commands.
std::filesystem::path   MaintenanceInstallation();
InstallationObservation ObserveInstallation(const std::filesystem::path& game_directory);
struct MaintenanceResult {
  std::string message;
  bool        changed = false, cancelled = false, ok = true;
};
// Verifies the selected payload before presenting the shared session review.
// Same-version and explicitly selected older releases use this repair path.
MaintenanceResult ReinstallRelease(const std::filesystem::path& game_directory, std::string_view bytes,
                                   const Package& package, bool newer_only = false);
std::string OpenMaintenance(std::wstring_view arguments = {});
bool        MaintenanceRequiresHandoff();
void        AwaitMaintenanceHostExit(uint32_t process_id, uint64_t created);
bool        ShowMaintenance();
void        RunMaintenanceWindow();
#if STFC_PROFILES_HOST
stfc::profiles::WindowsMaintenancePanelOptions MakeMaintenancePanelOptions(const std::filesystem::path& game);
// Opens the Mod tab through the same authenticated cached host as the Play tab.
void RunCachedProfilesMaintenanceWindow();
#endif
MaintenanceResult RestoreMaintenanceBackup(const std::filesystem::path& game_directory,
                                           std::string_view             expected_identity);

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

// Verified local packages remain selectable without the active recovery record
// or a network connection. Identities bind both retained bytes and today's DLL.
std::vector<RecoveryInfo> LocalMaintenanceBackups(const std::filesystem::path& game_directory);
// Explicit user action only. Preserves existing generated links before repair;
// custom links and links for another installation are never replaced.
std::string RepairMaintenanceShortcuts(const std::filesystem::path& game_directory);

// Worker-thread only. Revalidates the installation, current payload and retained prior payload.
RecoveryInfo InspectRecovery();
// Copies a freshly verified prior payload through the normal stage/apply path, capturing this launch's context.
std::string StageRecovery(std::string_view expected_identity);

struct RecoveryEntryInfo {
  std::string shortcut, details;
  std::string profiles_shortcut;
};
// Worker-thread only. Retains this host and creates the local recovery and Profiles shortcuts.
// Never changes the installed DLL, configuration, or running game sessions.
RecoveryEntryInfo PrepareRecoveryEntry();

enum class ReviewOutcome { Waiting, Presented, Accepted, Existing, Cancelled, Unconfirmed, Failed };
struct ApplyResult {
  ReviewOutcome outcome = ReviewOutcome::Failed;
  std::string   details;
};
// Only Accepted transfers shutdown custody to the confirmed session coordinator.
ApplyResult ApplyStaged();
// Exact retained helper liveness, for recovering the in-game UI if normal
// closure was refused and that game survives the maintenance window.
bool        HandoffRunning();
bool        ReviewPending();
std::string ShowUpdateReview(bool existing = false);
bool        Staged();
std::string StagedTag();

// Durable descriptor for a future reviewed after-exit owner; no path or command is accepted from the network.
std::filesystem::path StagedJournal();
// Opens the installation-session preview in the verified cached host. Opening
// does not close a game; the native view requires explicit confirmation.
std::string OpenSessionRestart();
} // namespace mod_updates::windows
#endif
