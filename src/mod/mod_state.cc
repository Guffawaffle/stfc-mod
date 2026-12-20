// State owner ported from downstream 45d1deaffddc3706e5c8232cf746ca46ef67be91.
#include "mod_state.h"
#include "release_index.h"
#include "text.h"

#ifndef MOD_STATE_FIXTURE_PATH
#include "features/features.h"
#include "file.h"
#endif
#include "pinned_ship_state.h"

#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_set>

#if _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

namespace
{
std::filesystem::path state_path()
{
#ifdef MOD_STATE_FIXTURE_PATH
  return MOD_STATE_FIXTURE_PATH;
#else
  if (File::HasCustomNames()) {
    auto config_path = File::Path(File::Config());
    auto state_name  = config_path.stem();
    state_name += ".state.json";
    return config_path.parent_path() / state_name;
  }
  return File::Path("community_patch_state.json", true);
#endif
}

class StateFileLock
{
public:
  explicit StateFileLock(const std::filesystem::path& path, int maximum_attempts)
  {
    lock_path = path;
    lock_path += ".lock";

    for (int attempt = 0; attempt < maximum_attempts; ++attempt) {
#if _WIN32
      handle = CreateFileW(lock_path.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
      if (handle != INVALID_HANDLE_VALUE) {
        return;
      }
      const auto error = GetLastError();
      if (error != ERROR_SHARING_VIOLATION && error != ERROR_LOCK_VIOLATION) {
        break;
      }
#else
      descriptor = open(lock_path.c_str(), O_CREAT | O_RDWR, 0600);
      if (descriptor < 0) {
        break;
      }
      if (flock(descriptor, LOCK_EX | LOCK_NB) == 0) {
        return;
      }
      const auto error = errno;
      close(descriptor);
      descriptor = -1;
      if (error != EWOULDBLOCK && error != EAGAIN) {
        break;
      }
#endif
      if (attempt + 1 < maximum_attempts) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
    }
  }

  ~StateFileLock()
  {
#if _WIN32
    if (handle != INVALID_HANDLE_VALUE) {
      CloseHandle(handle);
    }
#else
    if (descriptor >= 0) {
      flock(descriptor, LOCK_UN);
      close(descriptor);
    }
#endif
  }

  StateFileLock(const StateFileLock&)            = delete;
  StateFileLock& operator=(const StateFileLock&) = delete;

  bool acquired() const
  {
#if _WIN32
    return handle != INVALID_HANDLE_VALUE;
#else
    return descriptor >= 0;
#endif
  }

private:
  std::filesystem::path lock_path;
#if _WIN32
  HANDLE handle = INVALID_HANDLE_VALUE;
#else
  int descriptor = -1;
#endif
};

std::filesystem::path temporary_state_path(const std::filesystem::path& path)
{
  static std::atomic_uint64_t sequence{0};
  auto                        temporary_path = path;
#if _WIN32
  const auto process_id = static_cast<uint64_t>(GetCurrentProcessId());
#else
  const auto process_id = static_cast<uint64_t>(getpid());
#endif
  temporary_path += "." + std::to_string(process_id) + "." + std::to_string(++sequence) + ".tmp";
  return temporary_path;
}

bool replace_state_file(const std::filesystem::path& temporary_path, const std::filesystem::path& path)
{
#if _WIN32
  if (MoveFileExW(temporary_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
    return true;
  }
  spdlog::warn("[ModState] unable to replace state file '{}' (Windows error {})", path.string(), GetLastError());
#else
  std::error_code error;
  std::filesystem::rename(temporary_path, path, error);
  if (!error) {
    return true;
  }
  spdlog::warn("[ModState] unable to replace state file '{}': {}", path.string(), error.message());
#endif
  std::error_code cleanup_error;
  std::filesystem::remove(temporary_path, cleanup_error);
  return false;
}

constexpr int                                          state_version            = 1;
constexpr auto                                         event_follows_key        = "event_follows";
constexpr auto                                         event_follow_sources_key = "event_follow_sources";
constexpr auto                                         event_last_seen_key      = "event_follow_last_seen";
constexpr std::pair<event_follow::Source, const char*> bulk_sources[]           = {{event_follow::Source::Sms, "sms"},
                                                                                   {event_follow::Source::Ams, "ams"},
                                                                                   {event_follow::Source::All, "all"}};

bool has_supported_state_version(const nlohmann::json& state, bool allow_missing)
{
  if (!state.is_object()) {
    return false;
  }
  const auto version = state.find("version");
  return version == state.end() ? allow_missing : version->is_number_integer() && *version == state_version;
}
} // namespace

namespace mod_state
{
std::optional<nlohmann::json> Read()
{
  const auto    path = state_path();
  std::ifstream file(path, std::ios::in | std::ios::binary);
  if (!file) {
    return std::nullopt;
  }

  try {
    auto state = nlohmann::json::parse(file);
    if (!has_supported_state_version(state, true)) {
      spdlog::warn("[ModState] ignored state file with unsupported shape or version '{}'", path.string());
      return std::nullopt;
    }
    return state;
  } catch (const std::exception& error) {
    spdlog::warn("[ModState] ignored invalid state file '{}': {}", path.string(), error.what());
    return std::nullopt;
  }
}

std::vector<std::string> ReadEventFollows(const nlohmann::json& state)
{
  std::vector<std::string> ids;
  if (!has_supported_state_version(state, true))
    return ids;
  const auto entries = state.find(event_follows_key);
  if (entries == state.end() || !entries->is_array())
    return ids;
  std::unordered_set<std::string_view> seen;
  for (const auto& entry : *entries) {
    const auto* id = entry.get_ptr<const std::string*>();
    if (id && StateWriter::ValidEventId(*id) && seen.insert(*id).second)
      ids.push_back(*id);
    if (ids.size() == StateWriter::MaximumEventFollows)
      break;
  }
  return ids;
}

event_follow::Sources ReadEventFollowSources(const nlohmann::json& state, const std::vector<std::string>& ids)
{
  event_follow::Sources sources;
  if (!has_supported_state_version(state, true) || ids.size() > StateWriter::MaximumEventFollows)
    return sources;
  const auto entries = state.find(event_follow_sources_key);
  if (entries == state.end() || !entries->is_object())
    return sources;
  // Only look up accepted follows. Unrecognized values protect the choice as handpicked.
  for (const auto& id : ids) {
    if (!StateWriter::ValidEventId(id))
      continue;
    const auto entry = entries->find(id);
    if (entry == entries->end() || !entry->is_string())
      continue;
    for (const auto& [source, name] : bulk_sources)
      if (*entry == name)
        sources.emplace(id, source);
  }
  return sources;
}

event_follow::LastSeen ReadEventLastSeen(const nlohmann::json& state, const std::vector<std::string>& ids)
{
  event_follow::LastSeen seen;
  if (!has_supported_state_version(state, true) || ids.empty() || ids.size() > StateWriter::MaximumEventFollows)
    return seen;
  const auto buckets = state.find(event_last_seen_key);
  if (buckets == state.end() || !buckets->is_object())
    return seen;
  const std::unordered_set<std::string_view> selected(ids.begin(), ids.end());
  for (const auto& [date, entries] : buckets->items()) {
    if (date.size() != 10 || !entries.is_array())
      continue;
    const auto seconds = ParseUtcTimestamp(date + "T00:00:00");
    if (!seconds || *seconds < 0)
      continue;
    const auto day = std::chrono::floor<std::chrono::days>(std::chrono::sys_seconds{std::chrono::seconds{*seconds}});
    for (const auto& entry : entries) {
      const auto* id = entry.get_ptr<const std::string*>();
      if (id && StateWriter::ValidEventId(*id) && selected.contains(*id)) {
        auto& saved = seen.dates[*id];
        saved.day   = std::max(saved.day, day);
      }
    }
  }
  return seen;
}

// The lock covers both the current selections and the dates. A delayed sighting cannot re-add a cleared ID,
// roll back another launcher's newer date or replace a real observation with a migration estimate.
static void write_event_days(nlohmann::json& state, const StateEdit& edit)
{
  const auto ids  = ReadEventFollows(state);
  auto       seen = ReadEventLastSeen(state, ids);
  for (size_t i = 0; i < edit.event_follows.size(); ++i) {
    const auto date  = edit.event_follow_days[i];
    auto [it, added] = seen.dates.try_emplace(edit.event_follows[i], date);
    if (!added && !date.baseline && it->second.day < date.day)
      it->second = date;
  }
  auto buckets = nlohmann::json::object();
  for (const auto& id : ids) {
    const auto it = seen.dates.find(id);
    if (it == seen.dates.end())
      continue;
    const std::chrono::year_month_day date{it->second.day};
    auto key = std::format("{:04}-{:02}-{:02}", int(date.year()), unsigned(date.month()), unsigned(date.day()));
    buckets[key].push_back(id);
  }
  if (buckets.empty())
    state.erase(event_last_seen_key);
  else
    state[event_last_seen_key] = std::move(buckets);
}

static bool update_state(const std::filesystem::path& path, const std::function<void(nlohmann::json&)>& update,
                         int lock_attempts, bool dates_only = false)
{
  StateFileLock lock(path, lock_attempts);
  if (!lock.acquired()) {
    spdlog::warn("[ModState] unable to lock state file '{}'", path.string());
    return false;
  }

  nlohmann::json state = nlohmann::json::object();
  try {
    std::ifstream existing(path, std::ios::in | std::ios::binary);
    if (existing) {
      state = nlohmann::json::parse(existing);
      if (!state.is_object()) {
        state = nlohmann::json::object();
      }
    } else if (dates_only) {
      // A missing file means the picks were removed. A sharing violation must allow the retry.
      std::error_code error;
      return !std::filesystem::exists(path, error) && !error;
    }
  } catch (const std::exception& error) {
    if (dates_only)
      return false;
    spdlog::warn("[ModState] replacing invalid state file '{}': {}", path.string(), error.what());
    state = nlohmann::json::object();
  }

  if (!has_supported_state_version(state, true)) {
    spdlog::warn("[ModState] refusing to update unsupported state version in '{}'", path.string());
    return false;
  }

  try {
    // A delayed observation cannot recreate deleted state. A real sighting that confirms a first-launch
    // estimate (or another session's update) needs no disk write when the bucket is already correct.
    if (dates_only) {
      const auto ids = state.find(event_follows_key);
      if (ids == state.end() || !ids->is_array() || ids->empty())
        return true;
    }
    const auto old_dates = dates_only ? state.value(event_last_seen_key, nlohmann::json{}) : nlohmann::json{};
    if (!state.contains("version")) {
      state["version"] = state_version;
    }
    update(state);
    if (dates_only && state.contains(event_last_seen_key) && state.at(event_last_seen_key) == old_dates)
      return true;
    if (!has_supported_state_version(state, false)) {
      spdlog::warn("[ModState] state update changed the reserved version field");
      return false;
    }
  } catch (const std::exception& error) {
    spdlog::warn("[ModState] state update failed: {}", error.what());
    return false;
  }

  std::string serialized_state;
  try {
    serialized_state = state.dump(2);
  } catch (const std::exception& error) {
    spdlog::warn("[ModState] state serialization failed: {}", error.what());
    return false;
  }

  const auto    temporary_path = temporary_state_path(path);
  std::ofstream file(temporary_path, std::ios::out | std::ios::binary | std::ios::trunc);
  if (!file) {
    spdlog::warn("[ModState] unable to open temporary state file '{}'", temporary_path.string());
    return false;
  }
  file << serialized_state << '\n';
  file.flush();
  const bool write_succeeded = file.good();
  file.close();
  if (!write_succeeded || file.fail()) {
    spdlog::warn("[ModState] unable to finish temporary state file '{}'", temporary_path.string());
    std::error_code cleanup_error;
    std::filesystem::remove(temporary_path, cleanup_error);
    return false;
  }
  return replace_state_file(temporary_path, path);
}

bool Update(const std::function<void(nlohmann::json&)>& update)
{ return update_state(state_path(), update, 50); }

bool TryUpdate(const std::function<void(nlohmann::json&)>& update)
{ return update_state(state_path(), update, 1); }

static std::atomic<StateWriter*> async_writer{nullptr};

void BeginQuitDrain()
{
  if (auto* writer = async_writer.load(std::memory_order_acquire))
    writer->BeginDrain();
}
bool QuitDrained()
{
  auto* writer = async_writer.load(std::memory_order_acquire);
  return !writer || writer->Drained();
}
void ResumeAfterQuitVeto()
{
  if (auto* writer = async_writer.load(std::memory_order_acquire))
    writer->Resume();
}

bool PrepareAsync()
{
  static std::mutex prepare_mutex;
  std::lock_guard   lock(prepare_mutex);
  if (async_writer.load(std::memory_order_acquire))
    return true;
  try {
    const auto path   = state_path();
    auto*      writer = new StateWriter([path](const StateEdit& edit) {
      const bool saved = update_state(
          path,
          [&edit](nlohmann::json& state) {
            if (edit.group == Group::OfficerOrder) {
              auto order = nlohmann::json::array();
              for (const auto id : edit.ids)
                order.push_back(std::to_string(id));
              state["officer_preset_order"] = std::move(order);
            } else if (edit.group == Group::ShipPins) {
              pinned_ship_state::WriteOrder(state, edit.ids);
              pinned_ship_state::WriteLegacyNames(state, edit.legacy_names);
            } else if (edit.group == Group::EventFollows) {
              state[event_follows_key] = edit.event_follows;
              auto sources             = nlohmann::json::object();
              for (size_t i = 0; i < edit.event_follows.size(); ++i)
                for (const auto& [source, name] : bulk_sources)
                  if (edit.event_follow_sources[i] == source)
                    sources[edit.event_follows[i]] = name;
              if (sources.empty())
                state.erase(event_follow_sources_key);
              else
                state[event_follow_sources_key] = std::move(sources);
              write_event_days(state, edit);
            } else if (edit.group == Group::EventLastSeen) {
              write_event_days(state, edit);
            } else if (edit.update_tag) {
              const auto& update = *edit.update_tag;
              auto&       scopes = state[update.scope];
              if (!scopes.is_object())
                scopes = nlohmann::json::object();
              auto& channel = scopes[mod_updates::ChannelKey(update.channel)];
              if (!channel.is_object())
                channel = nlohmann::json::object();
              if (update.tag.empty())
                channel.erase("ignored_tag");
              else
                channel["ignored_tag"] = update.tag;
            } else if (edit.group == Group::ConsoleOpacity) {
              auto& console = state["dev_console"];
              if (!console.is_object())
                console = nlohmann::json::object();
              console.erase("background_opacity");
              console["background_opacity_percent"] = edit.opacity_percent;
            }
          },
          50, edit.group == Group::EventLastSeen);
      if (!saved)
        spdlog::warn("[ModState] {} could not be saved; the failed receipt remains visible",
                     edit.group == Group::OfficerOrder    ? "Officer preset order"
                     : edit.group == Group::ShipPins      ? "Ship pin order"
                     : edit.group == Group::EventFollows  ? "Followed events"
                     : edit.group == Group::EventLastSeen ? "Tracker dates"
                     : edit.group == Group::UpdateIgnore  ? "Ignored mod update"
                                                          : "Debug console opacity");
      return saved;
    });
    async_writer.store(writer, std::memory_order_release);
    return true;
  } catch (...) {
    spdlog::warn("[ModState] background state saving is unavailable");
    return false;
  }
}

uint64_t QueueOfficerOrder(const std::vector<int64_t>& order)
{
  auto* writer = async_writer.load(std::memory_order_acquire);
  if (!writer || !StateWriter::Charge(order))
    return 0;
  try {
    return writer->Submit({Group::OfficerOrder, order, {}});
  } catch (...) {
    return 0;
  }
}

uint64_t QueueShipPins(const std::vector<int64_t>& ids, const std::vector<std::string>& names)
{
  auto* writer = async_writer.load(std::memory_order_acquire);
  if (!writer || !StateWriter::Charge(ids, names))
    return 0;
  try {
    return writer->Submit({Group::ShipPins, ids, names});
  } catch (...) {
    return 0;
  }
}

static uint64_t queue_event_edit(const std::vector<std::string>& ids, const event_follow::Sources* sources,
                                 const event_follow::LastSeen& history)
{
  auto* writer = async_writer.load(std::memory_order_acquire);
  if (!writer || ids.size() > StateWriter::MaximumEventFollows)
    return 0;
  try {
    StateEdit                            edit{sources ? Group::EventFollows : Group::EventLastSeen, {}, {}};
    std::unordered_set<std::string_view> seen;
    edit.event_follows.reserve(ids.size());
    edit.event_follow_days.reserve(ids.size());
    if (sources)
      edit.event_follow_sources.reserve(ids.size());
    const auto today = event_follow::Today();
    for (const auto& id : ids) {
      if (!StateWriter::ValidEventId(id))
        return 0;
      if (!seen.insert(id).second)
        continue;
      edit.event_follows.push_back(id);
      const auto date = history.dates.find(id);
      edit.event_follow_days.push_back(date == history.dates.end() ? event_follow::SeenDate{today, true}
                                                                   : date->second);
      if (sources) {
        const auto source = sources->find(id);
        edit.event_follow_sources.push_back(source == sources->end() ? event_follow::Source::Manual : source->second);
      }
    }
    return writer->Submit(std::move(edit));
  } catch (...) {
    return 0;
  }
}

uint64_t QueueEventFollows(const std::vector<std::string>& ids, const event_follow::Sources& sources,
                           const event_follow::LastSeen& seen)
{ return queue_event_edit(ids, &sources, seen); }

uint64_t QueueEventLastSeen(const std::vector<std::string>& ids, const event_follow::LastSeen& seen)
{ return queue_event_edit(ids, nullptr, seen); }

SaveStatus Status(Group group)
{
  auto* writer = async_writer.load(std::memory_order_acquire);
  return writer ? writer->Status(group) : SaveStatus{};
}

uint64_t QueueConsoleOpacity(int percent)
{
  auto* writer = async_writer.load(std::memory_order_acquire);
  if (!writer || percent < 0 || percent > 100)
    return 0;
  try {
    return writer->Submit({Group::ConsoleOpacity, {}, {}, percent});
  } catch (...) {
    return 0;
  }
}
uint64_t QueueUpdateIgnore(std::string_view scope, mod_updates::Channel channel, std::string_view tag)
{
  auto* writer = async_writer.load(std::memory_order_acquire);
  if (!writer || !scope.starts_with("mod_update_") || scope.size() > 64 || tag.size() > 96
      || mod_updates::ChannelKey(channel).empty() || (!tag.empty() && !mod_updates::ParseSubscribedTag(tag, channel)))
    return 0;
  try {
    return writer->Submit({Group::UpdateIgnore, {}, {}, 0, UpdateTag{std::string(scope), std::string(tag), channel}});
  } catch (...) {
    return 0;
  }
}
} // namespace mod_state

#ifndef MOD_STATE_FIXTURE_PATH
// Preparation retains one process-lifetime worker and its scoped path;
// it does not turn an admitted edit into an acknowledged durable receipt.
const Feature kModState{"ModState", nullptr, mod_state::PrepareAsync};
#endif
