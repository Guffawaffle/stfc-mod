#pragma once

#include "event_follow.h"

#include <algorithm>
#include <chrono>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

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

// The service reports a reusable signed ID, even for partial claims. Remember the
// submitted final round by value. Only a success can schedule a local model read.
class Claims
{
public:
  struct Request {
    event_follow::FinalClaim         claim;
    int64_t                          end;
    std::string_view                 type;
    std::optional<Clock::time_point> due;
    bool                             retry = false;
    bool                             final_page = false;

    // Only called after service success and a fresh check of this exact round.
    // A matching reward page can corroborate success while the list is undecided.
    bool Confirms(event_follow::FinalReward cached) const
    {
      using event_follow::FinalReward;
      return cached == FinalReward::Claimed || (final_page && cached == FinalReward::Unknown);
    }
  };

private:
  std::vector<Request>             requests;
  std::optional<Clock::time_point> next;

  static event_follow::Round* Target(std::span<event_follow::Round> rounds, int64_t key, Clock::time_point now)
  {
    event_follow::Round* found = nullptr;
    for (auto& round : rounds) {
      if (round.Expired(now) || (round.row.details_id != key && round.daily_event != key))
        continue;
      const auto type = round.row.type;
      if (found || round.daily_event || (type != "SMS" && type != "AMS" && type != "BP"))
        return nullptr;
      found = &round;
    }
    return found;
  }

public:
  // Failed requests have no success callback. Drop stale entries once per
  // submission, outside the loop over the members of Claim All.
  void Prune(std::span<const event_follow::Round> rounds, Clock::time_point now)
  {
    std::erase_if(requests, [&](const auto& r) {
      return std::ranges::none_of(rounds, [&](const auto& round) { return r.claim.Matches(round, now); });
    });
  }

  void Begin(std::span<event_follow::Round> rounds, int64_t key, Clock::time_point now, auto read)
  {
    if (!key)
      return;
    // Even a partial submission supersedes an earlier request.
    std::erase_if(requests, [key](const auto& r) { return r.claim.details_id == key; });
    const auto* round = Target(rounds, key, now);
    if (!round || round->row.reward != event_follow::FinalReward::Ready)
      return;
    const auto standing = read(*round);
    if (!standing)
      return;
    if (auto claim = event_follow::FinalClaim::Capture(*round, *standing))
      requests.push_back({std::move(*claim), round->row.end, round->row.type, {}});
  }

  void Success(int64_t key, Clock::time_point now)
  {
    for (auto& r : requests) {
      if (r.claim.details_id != key || r.due)
        continue;
      r.due = now;
      next  = std::min(next.value_or(now), now);
    }
  }

  bool AwaitingPage() const
  { return !requests.empty(); }

  // The game can draw the reward before the success notification. A page is
  // evidence for an existing request only. It never schedules a check itself.
  void RecordPage(int64_t key, std::string_view id, int64_t start, int64_t end, std::string_view type,
                  const event_milestones::Progress& page)
  {
    for (auto& r : requests) {
      if (r.claim.details_id == key && r.claim.id == id && r.claim.start == start && r.end == end && r.type == type
          && event_follow::FinalClaim::AtFinal(page, r.claim.total))
        r.final_page = true;
    }
  }

  bool Pending() const
  { return next.has_value(); }

  void Refresh(std::span<event_follow::Round> rounds, Clock::time_point now, auto check)
  {
    if (!next || now < *next)
      return;
    next.reset();
    for (auto& r : requests) {
      if (!r.due)
        continue;
      if (now >= *r.due) {
        auto* round = Target(rounds, r.claim.details_id, now);
        if (!round || !r.claim.Matches(*round, now) || round->row.end != r.end || round->row.type != r.type)
          continue;
        if (check(*round, std::as_const(r)) || r.retry)
          continue;
        // The success callback can run before the manager publishes the updated model.
        r.retry = true;
        r.due   = now + std::chrono::milliseconds(250);
      }
      next = std::min(next.value_or(*r.due), *r.due);
    }
    std::erase_if(requests, [now](const auto& r) { return r.due && *r.due <= now; });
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
