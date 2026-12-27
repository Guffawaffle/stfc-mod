#pragma once
#include "runtime_reload.h"
#include "settings/setting_metadata.h"
#include "toml_editor.h"
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <toml++/toml.h>

namespace runtime_config
{
// Startup only: retain the semantic disk value as the optimistic comparison base.
void Configure(const toml::table& loaded);
// Capture before opening the file. Only unacknowledged/session-only owner-thread
// intents are protected; the returned values survive completion during the read.
ReloadSnapshot CaptureReload();
struct ReloadAcceptance;
using ReloadAcceptancePlan = std::shared_ptr<ReloadAcceptance>;
// Prepare against untouched raw input before generating output or activating.
// A null plan requests a transient retry; preparation never retires live intent.
ReloadAcceptancePlan PrepareReloadAcceptance(const toml::table& raw, const ReloadSnapshot& captured);
// Commit only after activation succeeds. No file I/O or allocation occurs here.
bool CommitReloadAcceptance(const ReloadAcceptancePlan& plan) noexcept;
// Session-only values also need owner establishment/reload protection when
// the optional native quit/persistence hooks are disabled.
bool PrepareFrame();
// The shared frame owner also calls this during reload suspension, outside
// active teardown. Advances persistence shutdown only; no UI observer runs.
void PollShutdown();
// A deferred UI action must observe the same quit vote when scheduled and when run.
// Empty off the frame thread, without the quit hooks, or during shutdown.
std::optional<std::uint64_t> ActiveQuitVote() noexcept;
// Owner thread only. An admitted Sync write holds normal quit until the worker releases
// this token. An empty token means the write must not start.
std::shared_ptr<void> BeginSyncSave();
// Game/bootstrap thread after runtime initialization. Required frame delivery
// and quit hooks are distinct from the worker's lazy thread lifetime.
bool Install();
// Register one process-lifetime observer during patch installation. Called on
// the game thread when per-key status changes, never by the worker.
bool SetSaveStatusObserver(void (*observer)());
bool HasSaveFailures() noexcept;
// Game thread only. This is the preference for new setting edits, not the
// outcome of any earlier save; previously retained session intents stay temporary.
bool SavingEnabled() noexcept;
// Game thread only. The mode switch is the sole exception to session-only saves.
bool CanSaveSetting(const char* section, const char* key) noexcept;
// Definitions register their key once. Repeated registrations preserve the
// original startup comparison value and do not read or write the disk.
bool                     RegisterSetting(const char* section, const char* key) noexcept;
mod_settings::SaveStatus GetSaveStatus(const char* section, const char* key,
                                       const config_edit::Value& current) noexcept;
std::uint64_t            StatusSequence() noexcept;
void                     SaveSetting(const char* section, const char* key, config_edit::Value value,
                                     std::chrono::milliseconds delay = {}) noexcept;
// Deliberately temporary live changes still survive unrelated file reloads. This
// does not submit a write, alter a disk comparison base or claim save failure.
void RetainSessionIntent(const char* section, const char* key, config_edit::Value value) noexcept;
#if _WIN32
void ForceClose() noexcept;
#endif
} // namespace runtime_config
