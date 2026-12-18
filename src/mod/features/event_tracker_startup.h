#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace event_tracker_startup
{
// Observe a settled HUD before touching the cache. No network, timers or work on another thread.
struct Gate {
  using Clock = std::chrono::steady_clock;
  Clock::time_point                next{}, retry{};
  std::optional<Clock::time_point> since;
  int32_t                          section  = 0;
  int                              attempts = 0;
  bool                             done     = false;

  bool Due(Clock::time_point now) const
  { return !done && now >= next; }

  bool Ready(Clock::time_point now, bool clear, int32_t current)
  {
    if (!Due(now))
      return false;
    next = now + std::chrono::milliseconds(500);
    if (!clear || current != section) {
      since.reset();
      section = current;
    }
    if (!clear)
      return false;
    if (!since)
      since = now;
    return now >= retry && now - *since >= std::chrono::seconds(3);
  }

  void Finish(Clock::time_point now, bool missing)
  {
    // Some old picks may never recur. Bound the startup checks even for a permanently missing ID.
    ++attempts;
    done  = !missing || attempts >= 4;
    retry = now + std::chrono::seconds(5 * attempts);
  }
};
} // namespace event_tracker_startup
