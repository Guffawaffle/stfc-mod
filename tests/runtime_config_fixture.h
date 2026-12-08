#pragma once
namespace mod_state
{
inline bool draining = false, settled = true;
inline void BeginQuitDrain()
{ draining = true; }
inline bool QuitDrained()
{ return settled; }
inline void ResumeAfterQuitVeto()
{ draining = false; }
} // namespace mod_state
#include "runtime_reload.h"
#include "toml_editor.h"
#if _WIN32
#include <Windows.h>
#endif
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

struct Config {
  struct Control {
    bool save_settings = true;
  } control;
  inline static unsigned reads   = 0;
  inline static unsigned reloads = 0;
  static void            ReloadIfChanged()
  { ++reloads; }
  static Config& Get()
  {
    ++reads;
    static Config config;
    return config;
  }
};

namespace spdlog
{
template <class... Args> void warn(const char*, Args&&...) {}
template <class... Args> void info(const char*, Args&&...) {}
} // namespace spdlog
namespace config_edit
{
// Controllable boundary; the fixture below includes the actual adapter bodies.
struct RuntimeConfigWriter {
  struct Status {
    std::uint64_t        revision = 0;
    Outcome              outcome  = Outcome::AlreadySaved;
    bool                 pending = false, registered = true;
    std::optional<Value> subject;
  };
  struct ReloadObservation {
    bool                              registered = false, busy = false;
    std::uint64_t                     version = 0;
    std::optional<Value>              acknowledged;
    bool                              acknowledged_representable = true;
    std::vector<std::optional<Value>> owned_values;
    bool                              neutral         = false;
    std::uint64_t                     acknowledgement = 1;
    Status                            status;
  };
  struct ExternalValue {
    std::pair<std::string, std::string> identity;
    std::uint64_t                       version;
    std::optional<Value>                value;
    bool                                representable = true;
  };
  struct ReloadVersion {
    std::pair<std::string, std::string> identity;
    std::uint64_t                       version;
  };
  std::map<std::pair<std::string, std::string>, ReloadObservation> reload;
  std::uint64_t                                                    StatusSequence() const
  { return submissions; }
  bool Register(std::string section, std::string key, std::optional<Value> initial)
  {
    if (stopped)
      return false;
    reload.try_emplace({std::move(section), std::move(key)},
                       ReloadObservation{true, false, 1, initial, true, {initial}});
    return true;
  }
  Status GetStatus(std::string_view section, std::string_view key) const
  {
    if (const auto found = reload.find({std::string(section), std::string(key)});
        found != reload.end() && found->second.neutral)
      return {0, Outcome::AlreadySaved, false, true, {}};
    return {submissions, failures ? Outcome::IoError : Outcome::Saved, work, true, desired};
  }
  ReloadObservation ObserveReload(std::string_view section, std::string_view key)
  {
    const auto found = reload.find({std::string(section), std::string(key)});
    if (found == reload.end()) {
      ReloadObservation result;
      result.status = GetStatus(section, key);
      return result;
    }
    auto& result = found->second;
    if (result.busy && !work) {
      result.busy = false;
      if (!failures) {
        result.acknowledged = result.owned_values.back();
        ++result.acknowledgement;
      }
      result.owned_values = {result.acknowledged};
      ++result.version;
    }
    result.status = GetStatus(section, key);
    return result;
  }
  bool CanAdoptExternal(std::span<const ExternalValue> values,
                        std::span<const ReloadVersion> observations = {}) noexcept
  {
    if ((stopped || cancelled) && (!values.empty() || !observations.empty()))
      return false;
    for (const auto& observation : observations) {
      const auto found = reload.find(observation.identity);
      if (found == reload.end() || found->second.busy || found->second.version != observation.version)
        return false;
    }
    for (const auto& value : values) {
      const auto found = reload.find(value.identity);
      if (found == reload.end() || found->second.busy || found->second.version != value.version)
        return false;
    }
    return true;
  }
  bool AdoptExternal(std::span<ExternalValue> values, std::span<const ReloadVersion> observations = {}) noexcept
  {
    if (!CanAdoptExternal(values, observations))
      return false;
    for (auto& value : values) {
      auto& target                      = reload.find(value.identity)->second;
      target.acknowledged               = std::move(value.value);
      target.acknowledged_representable = value.representable;
      target.owned_values.clear();
      target.neutral = true;
      ++target.version;
      ++target.acknowledgement;
    }
    return true;
  }
  std::optional<Value> desired;
  bool                 failures = false;
  bool                 HasFailures() const
  { return failures; }
  bool HasFailure(std::string_view, std::string_view) const
  { return failures; }
  bool     work = false, stopped = false, finished = false, cancelled = false;
  bool     block_cancel = false;
  unsigned submissions  = 0;
  void*    handle       = nullptr;
  bool     HasWork() const
  { return work; }
  void RequestCancelPending()
  { cancelled = true; }
  void Stop(bool cancel)
  {
    stopped   = true;
    cancelled = cancel;
    if (cancel && block_cancel) {
      std::puts("pending cancellation requested");
      std::fflush(stdout);
#if _WIN32
      Sleep(INFINITE); // Deadline must be independent of this stalled caller.
#endif
    }
  }
  bool PollStopped() const
  { return finished; }
  bool Resume()
  {
    if (!stopped || !finished || cancelled)
      return false;
    stopped = finished = false;
    return true;
  }
  void* NativeHandle() const
  { return handle; }
  unsigned Submit(const char*)
  { return stopped || failures ? 0 : ++submissions; }
  unsigned Submit(const char* section, const char* key, Value value, std::chrono::milliseconds)
  {
    if (const auto found = reload.find({section, key}); found != reload.end() && !stopped && !failures) {
      auto& observed        = found->second;
      observed.busy         = work;
      observed.neutral      = false;
      observed.owned_values = {observed.acknowledged, value};
      if (!work) {
        observed.acknowledged = value;
        ++observed.acknowledgement;
        observed.owned_values = {value}; // A completed write is no longer an in-flight candidate.
      }
      ++observed.version;
    }
    desired = std::move(value);
    return Submit("");
  }
};
} // namespace config_edit

// Observe actual callback registration; tests must not manually call an Update
// that the adapter failed to arrange for the no-persistence case.
inline void (*fixture_update_callback)() = nullptr;
inline bool install_screen_manager_update_hook()
{ return true; }
inline bool register_screen_manager_update_callback(void (*callback)())
{
  fixture_update_callback = callback;
  return true;
}
