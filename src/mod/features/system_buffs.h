#pragma once

#include "features/hyperthermic_decay_state.h"

#include <algorithm>
#include <array>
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

// Preserve the native widget's order and distinction between benefits and
// penalties. The two hunt variants can briefly coexist. The Mirror clock has
// its own display and must never be counted as a ship ability.
template <typename Type, typename Read, typename Enumerate>
void SelectAbilities(Type regular, Type temporary, Type mirror, Read read, Enumerate enumerate)
{
  // A panel can be collapsed, between bindings, or still waiting for metadata.
  // The ship status itself is authoritative for both forms of Seek and Destroy.
  if (!read(regular, false))
    read(temporary, false);
  enumerate([&](Type type, bool debuff) {
    if (type != regular && type != temporary && type != mirror)
      read(type, debuff);
  });
}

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
