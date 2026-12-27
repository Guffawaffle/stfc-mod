#pragma once

#include <chrono>

// Never retain a borrowed widget between frames. Back off only after an empty
// search. A bind or an active owner restores immediate input and cleanup.
struct IdleSearch {
  using Clock = std::chrono::steady_clock;
  Clock::time_point next{};

  constexpr bool Due(Clock::time_point now) const
  { return now >= next; }

  constexpr void Miss(Clock::time_point now)
  { next = now + std::chrono::milliseconds(125); }

  constexpr void Wake()
  { next = {}; }
};
