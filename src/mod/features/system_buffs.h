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

  void AddMantis(std::span<const Observation> buffs)
  {
    for (const auto& buff : buffs) {
      auto slot = MantisSlot(buff.id);
      if (!slot)
        continue;
      // Last native entry wins, matching the retained widget source. Only
      // show a timer when we can measure it against the server clock.
      auto& entry = entries[*slot];
      if (buff.expiryTicks && buff.remainingSeconds && hyperthermic_decay::IsActive(buff))
        entry = buff;
      else
        entry.reset();
    }
  }
};
} // namespace system_buffs
