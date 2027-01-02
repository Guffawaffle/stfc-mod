#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct FleetPlayerData;

namespace dock_timer
{
enum Signal : uint32_t {
  Start       = 1,
  Roster      = 2,
  Panel       = 4,
  Activation  = 8,
  Skills      = 16,
  Buffs       = 32,
  CooldownEnd = 64,
  EffectEnd   = 128,
  FleetStatus = 256,
  Selection   = 512,
  Views       = 1024,
  Recover     = 2048
};

// A failed observation can outlive the notification that requested it.
// Successful empty reads stay idle. Persistent failures wait for a new event.
struct Retry {
  using Clock = std::chrono::steady_clock;
  Clock::time_point due{Clock::time_point::max()};
  unsigned          attempt{};

  bool Take(Clock::time_point now)
  {
    if (now < due)
      return false;
    due = Clock::time_point::max();
    return true;
  }

  void Finish(Clock::time_point now, bool complete)
  {
    if (complete)
      *this = {};
    else {
      Take(now);
      if (attempt < 3 && due == Clock::time_point::max())
        due = now + std::chrono::milliseconds(250 << (2 * attempt++));
    }
  }
};

// Only scalar identifiers cross the callback boundary. Preserve each changed
// fleet even when a response updates several of them in the same frame.
struct Batch {
  uint32_t                 signals{};
  std::array<int64_t, 10>  fleets{};
  size_t                   count{};
  bool                     all{};
  Retry::Clock::time_point at{};

  void Include(int64_t id)
  {
    if (all || (id > 0 && std::ranges::find(fleets, id) != fleets.end()))
      return;
    if (id <= 0 || count == fleets.size())
      all = true;
    else
      fleets[count++] = id;
  }

  bool ForFleet(int64_t id) const
  { return (signals & FleetStatus) && (all || std::ranges::find(fleets, id) != fleets.end()); }
};

class Pending
{
  std::atomic<uint32_t> signals{};
  std::mutex            mutex;
  Batch                 owners;

public:
  bool Has(uint32_t mask) const
  { return (signals.load(std::memory_order_acquire) & mask) != 0; }

  void Mark(Signal reason) noexcept
  { signals.fetch_or(reason, std::memory_order_release); }

  void Status(int64_t fleet) noexcept
  {
    std::scoped_lock lock(mutex);
    owners.Include(fleet);
    Mark(FleetStatus);
  }

  Batch Take() noexcept
  {
    if (!signals.load(std::memory_order_acquire))
      return {};
    std::scoped_lock lock(mutex);
    owners.signals = signals.exchange(0, std::memory_order_acq_rel);
    return std::exchange(owners, Batch{});
  }
};

struct Identity {
  int32_t slot{};
  int64_t fleet{}, ship{};
  bool    operator==(const Identity&) const = default;
};

struct Entry {
  int64_t type{}, due{};
  int64_t ability{}, art{};
  bool    operator==(const Entry&) const = default;
};
using Entries = std::vector<Entry>;

inline void Add(Entries& entries, int64_t type, int64_t due, int64_t ability = 0)
{
  auto it = std::ranges::lower_bound(entries, type, {}, &Entry::type);
  if (it == entries.end() || it->type != type)
    entries.insert(it, {type, due, ability});
}

// Like Display::SetMantis, the last applicable Actian record wins, including
// an expired duplicate. Ordinary automatic buffs use the first active record.
inline void AddAutomatic(Entries& entries, Entry entry, bool mantis, int64_t now)
{
  auto it = std::ranges::lower_bound(entries, entry.type, {}, &Entry::type);
  if (it != entries.end() && it->type == entry.type) {
    if (mantis) {
      if (entry.due > now)
        *it = entry;
      else
        entries.erase(it);
    }
  } else if (entry.due > now) {
    entries.insert(it, entry);
  }
}

struct Sample {
  Entries entries;
  bool    valid{};
  Retry   retry{};

  bool Publish(Entries next, bool complete, Retry::Clock::time_point at = {})
  {
    retry.Finish(at, complete);
    const bool changed = valid != complete || (complete && entries != next);
    valid              = complete;
    if (complete)
      entries = std::move(next);
    return changed;
  }
};

struct Dock {
  Identity             owner;
  std::vector<int64_t> abilities;
  bool                 sampled{}, mapped{}, selectedBefore{};
  Sample               cooldowns, effects, metadata, automatic;
  bool                 Bind(Identity id)
  {
    if (owner == id)
      return false;
    *this = Dock{};
    owner = id;
    return true;
  }
};

// The selected panel still owns slot order, art and eligibility. Only a
// positive deadline for this exact ship and ability can replace a timer call.
struct ActiveCooldowns {
  Entries timers;
  int64_t now{};

  std::optional<int64_t> Remaining(int64_t ability) const
  {
    auto it = std::ranges::find(timers, ability, &Entry::ability);
    if (ability <= 0 || it == timers.end() || it->due <= now)
      return {};
    return it->due - now;
  }
};

inline ActiveCooldowns Snapshot(const Dock& dock, Identity owner, int64_t now)
{
  if (dock.owner != owner || !dock.cooldowns.valid || !dock.mapped)
    return {};
  return {dock.cooldowns.entries, now};
}

ActiveCooldowns SelectedCooldowns(FleetPlayerData* fleet, int64_t ship);

struct Options {
  bool buffs{}, cooldowns{}, opc{}, diagnostics{};
  bool operator==(const Options&) const = default;
  bool Visible() const
  { return buffs || cooldowns; }
  bool Active() const
  { return Visible() || diagnostics; }
  Options WithFleetBar(bool installed) const
  { return {buffs && installed, cooldowns && installed, opc && installed, diagnostics}; }
};

// Keep one wake time on the frame path. Each source owns its retry budget,
// independent of service startup, other ships, and the other rows on this ship.
inline Retry::Clock::time_point NextRecovery(const std::vector<Dock>& docks, Options options)
{
  auto next = Retry::Clock::time_point::max();
  for (const auto& dock : docks) {
    if (options.cooldowns || options.diagnostics)
      next = std::min(next, dock.cooldowns.retry.due);
    if (options.buffs || options.diagnostics)
      next = std::min({next, dock.effects.retry.due, dock.automatic.retry.due});
  }
  return next;
}

enum class Kind { Cooldown, Effect, Automatic };
struct Row {
  Kind  kind;
  Entry timer;
  bool  operator==(const Row&) const = default;
  bool  SameIcon(const Row& other) const
  { return kind == other.kind && timer.type == other.timer.type && timer.art == other.timer.art; }
};

// Expand the numeric parameter of a stock icon template. A missing or
// unrecognized template must not be sent to the asset loader as a literal.
inline std::string IconKey(std::string pattern, int64_t value)
{
  const auto at = pattern.find("{0}");
  if (at == std::string::npos || value <= 0)
    return {};
  pattern.replace(at, 3, std::to_string(value));
  return pattern.find_first_of("{}") == std::string::npos ? pattern : std::string{};
}

// The first row is closest to the ship. Keep different sources independent
// even if an ability and a status happen to use the same numeric ID.
inline void VisitRows(const Dock& dock, Options options, int64_t now, auto emit)
{
  const auto append = [&](Kind kind, const Sample& sample) {
    if (sample.valid)
      for (const auto& entry : sample.entries)
        if (entry.due > now)
          emit(kind, entry);
  };
  if (options.cooldowns)
    append(Kind::Cooldown, dock.cooldowns);
  if (options.buffs) {
    append(Kind::Effect, dock.effects);
    append(Kind::Automatic, dock.automatic);
  }
}

inline std::vector<Row> Rows(const Dock& dock, Options options, int64_t now)
{
  std::vector<Row> rows;
  VisitRows(dock, options, now, [&](Kind kind, const Entry& entry) { rows.push_back({kind, entry}); });
  return rows;
}

enum class Clearance { Idle, Timer, Opc };

constexpr float Bottom(bool selected, Clearance clearance)
{
  // Idle ships have only the corner badges to clear, even when selected.
  if (clearance == Clearance::Idle)
    return 6.f;
  return (selected ? 25.f : 15.f) + (clearance == Clearance::Opc ? 32.f : 0.f);
}

// Ticks until the next visible change in system_buffs::Countdown, including
// the switch to seconds just below an hour. Never wake to rediscover a timer.
constexpr int64_t NextChange(int64_t ticks, bool painted = true)
{
  if (ticks <= 0)
    return 0;
  constexpr int64_t second = 10'000'000;
  const int64_t     unit   = ticks <= 3600 * second ? second : ticks <= 86400 * second ? 60 * second : 3600 * second;
  const auto        change = (ticks - 1) % unit + 1;
  return painted ? change : std::min(second, change);
}

struct Work {
  bool cooldowns, effects, automatic;
};

inline Work Reads(const Batch& batch, const Dock& dock, bool fresh)
{
  auto       mask  = batch.signals;
  bool       all   = fresh || (mask & Start);
  const auto retry = [&](const Sample& sample) { return (mask & Recover) && batch.at >= sample.retry.due; };
  return {all || retry(dock.cooldowns) || (mask & (Skills | Activation))
              || ((mask & CooldownEnd) && (!dock.cooldowns.valid || !dock.cooldowns.entries.empty())),
          all || retry(dock.effects) || (mask & Activation) || batch.ForFleet(dock.owner.fleet)
              || ((mask & EffectEnd)
                  && (!dock.effects.valid || !dock.effects.entries.empty() || !dock.metadata.valid
                      || !dock.metadata.entries.empty())),
          all || retry(dock.automatic) || (mask & (Buffs | Roster)) || batch.ForFleet(dock.owner.fleet)};
}

inline const char* Compare(const Sample& prior, const Sample& live, int64_t now)
{
  if (!prior.valid || !live.valid)
    return "unknown";
  // Panel comparisons measure timer identity and deadline. They don't
  // acquire the dock-specific icon metadata.
  if (std::ranges::equal(prior.entries, live.entries, [](const Entry& a, const Entry& b) {
        return a.type == b.type && a.due == b.due && a.ability == b.ability;
      }))
    return live.entries.empty() ? "empty" : "match";
  if (prior.entries.empty())
    return "appeared";
  if (live.entries.empty() && std::ranges::all_of(prior.entries, [=](Entry e) { return e.due <= now; }))
    return "elapsed";
  return "different";
}
} // namespace dock_timer
