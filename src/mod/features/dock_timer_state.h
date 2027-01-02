#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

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
  Views       = 1024
};

// Only scalar identifiers cross the callback boundary. Preserve each changed
// fleet even when a response updates several of them in the same frame.
struct Batch {
  uint32_t                signals{};
  std::array<int64_t, 10> fleets{};
  size_t                  count{};
  bool                    all{};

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
  bool    operator==(const Entry&) const = default;
};
using Entries = std::vector<Entry>;

inline void Add(Entries& entries, int64_t type, int64_t due)
{
  auto it = std::ranges::lower_bound(entries, type, {}, &Entry::type);
  if (it == entries.end() || it->type != type)
    entries.insert(it, {type, due});
}

struct Sample {
  Entries entries;
  bool    valid{};

  bool Publish(Entries next, bool complete)
  {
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

struct Options {
  bool buffs{}, cooldowns{}, opc{}, diagnostics{};
  bool operator==(const Options&) const = default;
  bool Visible() const
  { return buffs || cooldowns; }
  bool Active() const
  { return Visible() || diagnostics; }
};

enum class Kind { Cooldown, Effect, Automatic };
struct Row {
  Kind  kind;
  Entry timer;
  bool  operator==(const Row&) const = default;
  bool  SameIcon(const Row& other) const
  { return kind == other.kind && timer.type == other.timer.type; }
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
inline std::vector<Row> Rows(const Dock& dock, Options options, int64_t now)
{
  std::vector<Row> rows;
  const auto       append = [&](Kind kind, const Sample& sample) {
    if (sample.valid)
      for (const auto& entry : sample.entries)
        if (entry.due > now)
          rows.push_back({kind, entry});
  };
  if (options.cooldowns)
    append(Kind::Cooldown, dock.cooldowns);
  if (options.buffs) {
    append(Kind::Effect, dock.effects);
    append(Kind::Automatic, dock.automatic);
  }
  return rows;
}

constexpr float Bottom(bool selected, bool opc)
{ return (selected ? 25.f : 15.f) + (opc ? 32.f : 0.f); }

// Ticks until the next visible change in system_buffs::Countdown, including
// the switch to seconds just below an hour. Never wake to rediscover a timer.
constexpr int64_t NextChange(int64_t ticks)
{
  if (ticks <= 0)
    return 0;
  constexpr int64_t second = 10'000'000;
  const int64_t     unit   = ticks <= 3600 * second ? second : ticks <= 86400 * second ? 60 * second : 3600 * second;
  return (ticks - 1) % unit + 1;
}

struct Work {
  bool cooldowns, effects, automatic;
};

inline Work Reads(const Batch& batch, const Dock& dock, bool fresh)
{
  auto mask = batch.signals;
  bool all  = fresh || (mask & Start);
  return {all || (mask & (Skills | Activation))
              || ((mask & CooldownEnd) && (!dock.cooldowns.valid || !dock.cooldowns.entries.empty())),
          all || (mask & Activation) || batch.ForFleet(dock.owner.fleet)
              || ((mask & EffectEnd)
                  && (!dock.effects.valid || !dock.effects.entries.empty() || !dock.metadata.valid
                      || !dock.metadata.entries.empty())),
          all || (mask & (Buffs | Roster)) || batch.ForFleet(dock.owner.fleet)};
}

inline const char* Compare(const Sample& prior, const Sample& live, int64_t now)
{
  if (!prior.valid || !live.valid)
    return "unknown";
  if (prior.entries == live.entries)
    return live.entries.empty() ? "empty" : "match";
  if (prior.entries.empty())
    return "appeared";
  if (live.entries.empty() && std::ranges::all_of(prior.entries, [=](Entry e) { return e.due <= now; }))
    return "elapsed";
  return "different";
}
} // namespace dock_timer
