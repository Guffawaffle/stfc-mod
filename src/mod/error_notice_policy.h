#pragma once

#include <chrono>
#include <cstdint>

namespace error_notice
{
using Clock = std::chrono::steady_clock;
struct RefreshGate {
  static constexpr auto kCooldown = std::chrono::seconds(60);
  Clock::time_point     next{};

  int64_t Remaining(Clock::time_point now) const
  { return now < next ? std::chrono::ceil<std::chrono::seconds>(next - now).count() : 0; }

  // Reserve before calling into the game, including a call that might reenter or throw after dispatch.
  bool Reserve(Clock::time_point now)
  {
    if (now < next)
      return false;
    next = now + kCooldown;
    return true;
  }
};
} // namespace error_notice
