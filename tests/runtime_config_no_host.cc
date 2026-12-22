#include "runtime_config_no_host.h"
#include "runtime_config.h"

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <utility>

namespace
{
runtime_config::ReloadSnapshot          protected_values;
std::size_t                             captures = 0;
std::size_t                             prepares = 0, commits = 0;
std::size_t                             queue_resets  = 0;
bool                                    fail_capture  = false;
bool                                    defer_prepare = false, fail_prepare = false;
toml::table                             accepted_raw;
std::vector<std::pair<std::string, std::string>> saved_settings;
std::function<void(const toml::table&)> commit_observer;
} // namespace

namespace runtime_config_fixture
{
void SetReloadSnapshot(runtime_config::ReloadSnapshot snapshot)
{ protected_values = std::move(snapshot); }
void SetCaptureFailure(bool fail)
{ fail_capture = fail; }
void SetPrepareDeferred(bool defer)
{ defer_prepare = defer; }
void SetPrepareFailure(bool fail)
{ fail_prepare = fail; }
void SetCommitObserver(std::function<void(const toml::table&)> observer)
{ commit_observer = std::move(observer); }
const std::vector<std::pair<std::string, std::string>>& SavedSettings()
{ return saved_settings; }
void Reset()
{
  saved_settings.clear();
  protected_values.clear();
  captures = 0;
  prepares = commits = 0;
  queue_resets       = 0;
  fail_capture       = false;
  defer_prepare = fail_prepare = false;
  accepted_raw.clear();
  commit_observer = {};
}
std::size_t CaptureCount() noexcept
{ return captures; }
std::size_t PrepareCount() noexcept
{ return prepares; }
std::size_t CommitCount() noexcept
{ return commits; }
std::size_t QueueResetCount() noexcept
{ return queue_resets; }
const toml::table& AcceptedRaw() noexcept
{ return accepted_raw; }
} // namespace runtime_config_fixture

void ResetQueueRecoveryTracking()
{ ++queue_resets; }
void ResetCargoDiagnostics() {}

namespace runtime_config
{
struct ReloadAcceptance {
  toml::table    raw;
  ReloadSnapshot captured;
};
std::optional<std::uint64_t> ActiveQuitVote() noexcept
{ return 0; }
bool RegisterSetting(const char*, const char*) noexcept
{ return true; }
void SaveSetting(const char* section, const char* key, config_edit::Value value, std::chrono::milliseconds) noexcept
{
  if (auto* name = std::get_if<std::string>(&value))
    saved_settings.emplace_back(std::string(section) + "." + key, *name);
}
void Configure(const toml::table& loaded)
{ accepted_raw = loaded; }
ReloadSnapshot CaptureReload()
{
  ++captures;
  if (fail_capture)
    throw std::runtime_error("synthetic reload protection capture failure");
  return protected_values;
}
ReloadAcceptancePlan PrepareReloadAcceptance(const toml::table& raw, const ReloadSnapshot& captured)
{
  ++prepares;
  if (fail_prepare)
    throw std::runtime_error("synthetic reload acceptance preparation failure");
  if (defer_prepare)
    return {};
  return std::make_shared<ReloadAcceptance>(ReloadAcceptance{raw, captured});
}
bool CommitReloadAcceptance(const ReloadAcceptancePlan& plan) noexcept
{
  if (!plan)
    return false;
  try {
    if (commit_observer)
      commit_observer(plan->raw);
    // The production adapter owns worker comparison/adoption; this fixture only
    // models exact captured-intent retirement around the real Config consumer.
    auto remaining = protected_values;
    auto next_raw  = plan->raw;
    std::erase_if(remaining.values, [&](const ReloadValue& current) {
      const auto found = std::ranges::find_if(plan->captured, [&](const ReloadValue& captured) {
        return current.section == captured.section && current.key == captured.key
               && current.intent_token == captured.intent_token && current.value == captured.value;
      });
      return found != plan->captured.end() && found->disk_baseline && !ReloadValueProtected(plan->raw, *found);
    });
    for (auto& current : remaining)
      if (current.disk_baseline)
        current.disk_baseline = ReadReloadDiskValue(plan->raw, current.section, current.key);
    protected_values = std::move(remaining);
    accepted_raw     = std::move(next_raw);
    ++commits;
    return true;
  } catch (...) {
    return false;
  }
}
} // namespace runtime_config
