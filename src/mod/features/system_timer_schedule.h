#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace system_timer
{
// Native time is in 100 ns ticks. Re-read the server-backed timer at the
// next displayed second, not a second after the last frame happened to run.
constexpr std::chrono::milliseconds Delay(int64_t ticks, bool mirror, bool events)
{
  using namespace std::chrono_literals;
  if (ticks <= 0)
    return mirror || !events ? 1s : 5s;
  constexpr int64_t ticks_per_second = 10'000'000;
  const auto        until            = (ticks - 1) % ticks_per_second + 1;
  return std::clamp(std::chrono::milliseconds((until + 9'999) / 10'000), 16ms, 1000ms);
}
} // namespace system_timer
