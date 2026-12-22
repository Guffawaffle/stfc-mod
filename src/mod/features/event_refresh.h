#pragma once

#include "event_follow.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace event_refresh
{
using Clock = event_follow::Clock;

// Wake only after native changes. Count frames, not individual models. Never postpone
// the deadline when more updates arrive, or the last one in a burst could be missed.
struct Queue {
  Clock::time_point next{};
  unsigned          frames = 0;
  bool              dirty  = false;
  std::optional<Clock::time_point> retry_at;

  bool Pending() const
  { return dirty || frames != 0 || retry_at.has_value(); }

  // One local read after the model settles, only for rows missed by a native wake.
  // Replacing a round drops its flag. A fresh batch supersedes outstanding retries.
  void Miss(event_follow::Round& round, Clock::time_point now)
  {
    using namespace std::chrono_literals;
    if (!round.WatchesOtherScores(now))
      return;
    round.retry_progress = true;
    const auto due       = std::min(*round.row.scoring_deadline, round.expires) <= now + 300ms ? now : now + 250ms;
    retry_at             = std::min(retry_at.value_or(due), due);
  }

  bool TakeRetry(Clock::time_point now)
  {
    if (!retry_at || now < *retry_at)
      return false;
    retry_at.reset();
    return true;
  }

  unsigned Take(Clock::time_point now, std::span<const event_follow::Round> rounds)
  {
    using namespace std::chrono_literals;
    if (std::exchange(dirty, false)) {
      ++frames;
      // A delayed check must not carry a still-valid update beyond the scoring window.
      if (now < next
          && std::ranges::any_of(
              rounds,
              [&](const auto& r) {
                return r.WatchesOtherScores(now) && std::min(*r.row.scoring_deadline, r.expires) <= next + 100ms;
              }))
        next = now;
    }
    if (!frames || now < next)
      return 0;
    retry_at.reset();
    next = now + 1s;
    return std::exchange(frames, 0u);
  }
};

// Keep a visit open across unresolved frames and tab switches. A settled non-event
// section is the first evidence that the player has left, not proof of request origin.
struct Visit {
  std::string_view                 screen{}, tab{};
  unsigned                         number = 0;
  bool                             inside = false;
  std::optional<Clock::time_point> left;

  bool Observe(std::string_view next, std::string_view visible_tab, Clock::time_point now)
  {
    if (next != "hub" && next != "selection")
      visible_tab = "unknown";
    if (next == screen && visible_tab == tab)
      return false;
    screen = next;
    tab    = visible_tab;
    if (screen == "unknown")
      return true;
    const bool visiting = screen == "hub" || screen == "selection" || screen == "detail" || screen == "leaderboard"
                          || screen == "event_store";
    if (visiting && !inside) {
      ++number;
      left.reset();
    } else if (!visiting && inside) {
      left = now;
    }
    inside = visiting;
    return true;
  }

  int64_t SinceExit(Clock::time_point now) const
  { return left ? std::chrono::duration_cast<std::chrono::milliseconds>(now - *left).count() : -1; }
};
} // namespace event_refresh
