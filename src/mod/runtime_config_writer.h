#pragma once

// Ported from downstream 45d1deaffddc3706e5c8232cf746ca46ef67be91. Pure file-worker ownership and per-key
// receipts only: no game objects, runtime hooks, profile discovery or UI lifecycle belong here.

#include "toml_editor.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <span>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace config_edit
{
// One owner for the configured file. Registration retains the startup semantic
// value; an explicitly accepted external reload can later adopt a new base.
class RuntimeConfigWriter
{
public:
  using Reporter = void (*)(std::string_view, std::string_view, Outcome);
  struct Completion {
    std::uint64_t revision = 0;
    Outcome       outcome  = Outcome::AlreadySaved;
  };
  struct Status {
    std::uint64_t        revision   = 0;
    Outcome              outcome    = Outcome::AlreadySaved;
    bool                 pending    = false;
    bool                 registered = false;
    std::optional<Value> subject; // Value described by this revision, including pending/failed attempts.
  };
  struct ReloadObservation {
    bool                              registered = false, busy = false;
    std::uint64_t                     version = 0;
    std::optional<Value>              acknowledged;
    bool                              acknowledged_representable = true;
    std::vector<std::optional<Value>> owned_values;
    std::uint64_t                     acknowledgement = 1;
    Status                            status;
  };
  struct ReloadVersion {
    std::pair<std::string, std::string> identity;
    std::uint64_t                       version = 0;
  };
  struct ExternalValue {
    std::pair<std::string, std::string> identity;
    std::uint64_t                       version = 0;
    std::optional<Value>                value;
    bool                                representable = true;
  };
  explicit RuntimeConfigWriter(std::filesystem::path path, Reporter report = nullptr);
  ~RuntimeConfigWriter(); // Tests/explicit owners only; game adapter has process lifetime.
  // Idempotent for known keys: a repeated registration never rebases its value.
  // Runtime submissions may update only keys registered by their definitions.
  bool          Register(std::string section, std::string key, std::optional<Value> initial);
  std::uint64_t Submit(std::string section, std::string key, Value desired, std::chrono::milliseconds delay = {});
  void          Stop(bool cancel_pending);
  // Publish force-close cancellation before native deadline setup, without a lock.
  void       RequestCancelPending();
  Completion LastCompletion();
  Status     GetStatus(std::string_view section, std::string_view key);
  // Read-only receipts for a reload captured before disk I/O. Owned values
  // distinguish our earlier queued/in-flight writes from external edits.
  ReloadObservation ObserveReload(std::string_view section, std::string_view key);
  // The caller supplies only manually changed values accepted by its reload
  // transaction. Check before activation; commit afterwards, without I/O or
  // allocation. Both reject affected work and stale per-key versions atomically.
  bool CanAdoptExternal(std::span<const ExternalValue> values,
                        std::span<const ReloadVersion> observations = {}) noexcept;
  bool AdoptExternal(std::span<ExternalValue> values, std::span<const ReloadVersion> observations = {}) noexcept;
  std::uint64_t StatusSequence() const
  { return status_sequence_.load(); }
  bool HasWork() const
  { return has_work_.load(); }
  bool HasFailures() const
  { return has_failures_.load(); }
  // Failure-path query: lets a caller distinguish a tracked failed attempt from
  // an untracked rejection. A same-key retry can clear the former normally.
  bool HasFailure(std::string_view section, std::string_view key);
  // Owner thread only, like Submit. On Windows this observes native thread exit
  // before joining; it never joins a still-running worker on a game callback.
  bool PollStopped();
  // After PollStopped confirms termination, a native quit veto can reopen
  // admission without discarding acknowledged values or per-key failures.
  bool Resume();
#if _WIN32
  void* NativeHandle(); // Owner thread only; caller must duplicate before retaining.
#endif
private:
  struct Pending {
    std::uint64_t                         revision;
    Request                               edit;
    std::chrono::steady_clock::time_point ready;
  };
  void                  Run();
  std::filesystem::path path_;
  using Key = std::pair<std::string, std::string>;
  struct Saved {
    std::optional<Value> value;
    bool                 failed = false;
    Status               status;
    bool                 representable   = true;
    std::uint64_t        version         = 1;
    std::uint64_t        acknowledgement = 1;
  };
  bool CanAdoptExternalLocked(std::span<const ExternalValue> values, std::span<const ReloadVersion> observations) const;
  std::map<Key, Saved>       saved_;
  Reporter                   report_;
  TomlEditor                 editor_;
  std::mutex                 mutex_;
  std::condition_variable    wake_;
  std::thread                worker_;
  std::map<Key, Pending>     pending_;
  std::optional<Pending>     in_flight_;
  Completion                 completion_;
  std::uint64_t              revision_ = 0;
  bool                       stopping_ = false;
  std::atomic_bool           has_work_{false}, finished_{false}, cancel_pending_{false};
  std::atomic_bool           has_failures_{false};
  std::atomic<std::uint64_t> status_sequence_{0};
};
} // namespace config_edit
