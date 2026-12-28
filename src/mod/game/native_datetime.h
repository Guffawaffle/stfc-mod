#pragma once

#include <cstdint>

namespace game_time
{
// Native System.DateTime includes a two-bit Kind field above the tick count.
struct DateTime {
  uint64_t data;
  constexpr int64_t Ticks() const
  { return static_cast<int64_t>(data & UINT64_C(0x3fffffffffffffff)); }
};
static_assert(sizeof(DateTime) == 8);
} // namespace game_time
