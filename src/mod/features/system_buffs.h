#pragma once

#include "features/hyperthermic_decay_state.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace system_buffs
{
using hyperthermic_decay::Observation;

// Client 282 Actian automatic consumables with the SelfHullMantis condition.
// The game evaluates fleet eligibility. A player buff's activator is not its recipient.
inline constexpr int64_t kMantisHull = 1851148569;
struct Effect {
  int64_t     id;
  const char* symbol;
  const char* fallback;
};
// The suffixes on Actian Chrysalis names are glyphs in the hostile label font.
inline constexpr std::array<Effect, 3> kMantisEffects{{
    {3592496735, "\u21c2", "+1"}, // Bonus attacks
    {1163357351, "\u21c1", "CC"}, // Critical chance
    {2880415454, "\u21c0", "CD"}, // Critical damage
}};

inline constexpr size_t kAmplifiers = hyperthermic_decay::kBuffDefinitions.size();
inline constexpr size_t kSlots      = kAmplifiers + kMantisEffects.size();

constexpr std::optional<size_t> MantisSlot(int64_t id)
{
  for (size_t i = 0; i < kMantisEffects.size(); ++i)
    if (kMantisEffects[i].id == id)
      return kAmplifiers + i;
  return std::nullopt;
}

// HUD slots include all Beam levels. The diagnostic mask starts at the first Actian effect.
constexpr int32_t MantisBit(size_t slot)
{
  static_assert(kMantisEffects.size() < 32);
  return slot >= kAmplifiers && slot < kSlots ? static_cast<int32_t>(1u << (slot - kAmplifiers)) : 0;
}

// Zero is an authoritative empty ship list. Only an unreadable list warrants a player lookup.
constexpr bool NeedsMantisFallback(bool selected, int32_t automaticMask)
{ return selected && automaticMask < 0; }

// Cache positions only. BuffData can refresh in place, and the selected
// Mantis may change without an edit to the player's list.
struct PlayerBuffIndex {
  using Clock = std::chrono::steady_clock;
  struct Match {
    int32_t index;
    int64_t id;
  };
  std::vector<Match>     matches;
  std::optional<int32_t> version;
  int32_t                size{};
  Clock::time_point      refresh{};

  void Invalidate()
  {
    matches.clear();
    version.reset();
  }

  bool Current(bool sameList, std::optional<int32_t> revision, int32_t count, Clock::time_point now) const
  { return sameList && revision && version == revision && size == count && now < refresh; }

  bool Rebuild(std::optional<int32_t> revision, int32_t count, Clock::time_point now, auto readId)
  {
    Invalidate();
    if (count < 0)
      return false;
    for (int32_t i = 0; i < count; ++i) {
      const auto id = readId(i);
      if (!id) {
        Invalidate();
        return false;
      }
      if (MantisSlot(*id) || hyperthermic_decay::FindBuff(*id))
        matches.push_back({i, *id});
    }
    size    = count;
    version = revision;
    refresh = now + std::chrono::seconds(5);
    return true;
  }
};

// Keep the fleet comparison lazy. It calls game code and only applies to Actian effects.
inline std::optional<size_t> Slot(int64_t id, bool amplifiers, auto appliesToMantis)
{
  if (auto slot = MantisSlot(id))
    return appliesToMantis() ? slot : std::nullopt;
  if (amplifiers) {
    if (const auto* def = hyperthermic_decay::FindBuff(id))
      return static_cast<size_t>(def - hyperthermic_decay::kBuffDefinitions.data());
  }
  return std::nullopt;
}

inline std::string Caption(size_t slot, bool hostile_font)
{
  if (slot < kAmplifiers)
    return std::to_string(hyperthermic_decay::kBuffDefinitions[slot].hostileLevel);
  const auto& effect = kMantisEffects[slot - kAmplifiers];
  return hostile_font ? effect.symbol : effect.fallback;
}

inline std::string Countdown(int64_t seconds)
{ return std::format("{}:{:02}", seconds / 60, seconds % 60); }

// Observe consecutive ScreenManager.Update intervals, including the one that starts
// with a tagged sample. Report three frames later so the logger is outside that window.
struct FrameWindow {
  using Clock = std::chrono::steady_clock;
  struct Marker {
    int32_t          frame{};
    uint32_t         sample{};
    std::string_view event;
  };
  std::array<int64_t, 6> intervals{};
  std::array<Marker, 3>  pending{};
  Clock::time_point      last{};
  int32_t                frame{-1};

  void Tick(int32_t number, Clock::time_point now, auto report)
  {
    if (number == frame)
      return;
    if (frame < 0 || int64_t(number) != int64_t(frame) + 1) {
      // A gap, a scene reload or missing frame ID cannot supply a frame time.
      pending = {};
      intervals.fill(-1);
    } else {
      std::shift_left(intervals.begin(), intervals.end(), 1);
      intervals.back() = std::chrono::duration_cast<std::chrono::microseconds>(now - last).count();
      if (!pending.front().event.empty())
        report(pending.front(), intervals);
      std::shift_left(pending.begin(), pending.end(), 1);
      pending.back() = {};
    }
    last  = now;
    frame = number;
  }

  void Mark(uint32_t sample, std::string_view event)
  {
    if (frame >= 0)
      pending.back() = {frame, sample, event};
  }
};

// A matched panel supplies the native order and group. The fleet may supply
// more types, including ones the client added since the mod was built.
template <typename Type> struct AbilityTypes {
  struct Entry {
    Type                type;
    std::optional<bool> debuff;
  };
  std::vector<Entry> entries;

  void Add(Type type, Type mirror, std::optional<bool> debuff = {})
  {
    if (static_cast<int32_t>(type) <= 0 || type == mirror)
      return;
    for (auto& item : entries) {
      if (item.type == type) {
        if (!item.debuff)
          item.debuff = debuff;
        return;
      }
    }
    entries.push_back({type, debuff});
  }
};

constexpr int64_t AbilitySeconds(int64_t ticks)
{ return ticks > 0 ? 1 + (ticks - 1) / 10'000'000 : 0; }

// Keep long cooldowns within a single icon's caption. Round up until expiry.
inline std::string CooldownText(int64_t seconds)
{
  if (seconds <= 0)
    return {};
  if (seconds < 3600)
    return std::format("{:02}:{:02}", seconds / 60, seconds % 60);
  const auto minutes = 1 + (seconds - 1) / 60;
  if (minutes < 24 * 60)
    return std::format("{}h{:02}m", minutes / 60, minutes % 60);
  const auto hours = 1 + (minutes - 1) / 60;
  return std::format("{}d{:02}h", hours / 24, hours % 24);
}

// The action panel can disappear behind a target. Continue only timers we
// actually saw for this ship, using the last reading as an upper bound.
struct Cooldowns {
  using Clock = std::chrono::steady_clock;
  using Ticks = std::chrono::duration<int64_t, std::ratio<1, 10'000'000>>;
  struct Entry {
    int64_t ability;
    size_t  slot;
    int64_t remaining;
  };
  std::vector<Entry>     entries;
  std::optional<int64_t> ship;
  Clock::time_point      sampled{};

  // Return true when the caller should take a fresh action panel snapshot.
  bool Begin(std::optional<int64_t> selected, bool targeting, Clock::time_point now)
  {
    if (!selected || ship != selected || !targeting)
      entries.clear();
    else {
      const auto elapsed = std::chrono::duration_cast<Ticks>(now - sampled).count();
      for (auto& entry : entries)
        entry.remaining -= elapsed;
      std::erase_if(entries, [](const auto& entry) { return entry.remaining <= 0; });
    }
    ship    = selected;
    sampled = now;
    return selected.has_value() && !targeting;
  }

  bool Add(int64_t ability, size_t slot, int64_t remaining, bool infinite)
  {
    if (!ship || ability <= 0 || infinite || remaining <= 0
        || std::ranges::find(entries, ability, &Entry::ability) != entries.end())
      return false;
    entries.push_back({ability, slot, remaining});
    return true;
  }
};

// Right-to-left, wrapping at the width of eight normal HUD icons. A missing
// template takes no space, and automatic buffs move up when the timers expire.
constexpr float kAbilityWidth = 416.f;

inline float TimerExtent(float native, float maximum)
{ return std::isfinite(native) && native > 0 ? std::clamp(native, 40.f, maximum) : 48.f; }

struct AbilityLayout {
  struct Offset {
    float x, y;
  };
  float x{}, y{}, line{};
  float Height() const
  { return y + line; }

  Offset Add(float width, float height)
  {
    if (x > 0 && x + width > kAbilityWidth) {
      y = Height();
      x = line = 0;
    }
    const Offset result{x, y};
    x += width + 4;
    line = std::max(line, height + 4);
    return result;
  }
};

// Each sample starts empty. Losing fleet eligibility cannot leave timers
// from another ship or invalidate the player-wide amplifiers.
struct Display {
  std::vector<std::optional<Observation>> entries = std::vector<std::optional<Observation>>(kSlots);

  // Dedicated timers keep their own switches, even when the native list also contains them.
  bool AddShipBuff(const Observation& buff)
  {
    if (buff.expired || !buff.id || MantisSlot(buff.id) || hyperthermic_decay::FindBuff(buff.id))
      return false;
    for (size_t i = kSlots; i < entries.size(); ++i)
      if (entries[i]->id == buff.id)
        return false;
    entries.emplace_back(buff);
    return true;
  }

  void AddAmplifiers(const hyperthermic_decay::Rows& rows)
  {
    if (!hyperthermic_decay::SummarizeRows(rows).valuesValid)
      return;
    for (size_t i = 0; i < rows.entries.size(); ++i)
      if (rows.entries[i] && hyperthermic_decay::IsActive(rows.entries[i]->observation))
        entries[i] = rows.entries[i]->observation;
  }

  // Last native entry wins, including an expired duplicate. Never invent a
  // countdown when the server clock is unavailable.
  void SetMantis(size_t slot, const Observation& buff)
  {
    auto& entry = entries[slot];
    if (buff.expiryTicks && buff.remainingSeconds && hyperthermic_decay::IsActive(buff))
      entry = buff;
    else
      entry.reset();
  }

  void AddMantis(std::span<const Observation> buffs)
  {
    for (const auto& buff : buffs)
      if (auto slot = MantisSlot(buff.id))
        SetMantis(*slot, buff);
  }
};
} // namespace system_buffs
