// Local fixture: clang-cl /std:c++latest /EHsc /Isrc/mod tests/event_refresh_test.cc
#include "features/event_refresh.h"

#include <array>
#include <cassert>
#include <chrono>

int main()
{
  using namespace event_refresh;
  using namespace std::chrono_literals;
  const Clock::time_point            t{10s};
  std::array<event_follow::Round, 1> rounds{
      event_follow::Round{"rally", 100, t + 1h,
                          event_follow::MakeRow("Rally", "AMS", "", 200, event_follow::FinalReward::Pending,
                                                {2, 4, 5700, 10000}, {t + 1h, {}}, -42)}};
  Queue q;
  assert(!q.Pending() && !q.Take(t, rounds));
  // Replay nine native change frames over 1.924 seconds. Even hundreds of
  // individual model merges in one frame must only schedule one check.
  int      checks = 0;
  unsigned frames = 0;
  for (auto step : {0ms, 526ms, 618ms, 833ms, 1093ms, 1480ms, 1599ms, 1837ms, 1924ms}) {
    for (int i = 0; i < 400; ++i)
      q.dirty = true;
    if (const auto count = q.Take(t + step, rounds)) {
      ++checks;
      frames += count;
    }
  }
  assert(checks == 2 && frames == 5 && q.Pending());
  assert(!q.Take(t + 2092ms, rounds));
  assert(q.Take(t + 2093ms, rounds) == 4 && !q.Pending());
  for (int i = 0; i < 18000; ++i)
    assert(!q.Take(t + 3s + i * 16ms, rounds));
  q       = {};
  q.dirty = true;
  assert(q.Take(t, rounds) == 1);
  q.dirty = true;
  assert(!q.Take(t + 1ms, rounds));
  q = {};
  assert(!q.Pending() && !q.Take(t + 2s, rounds));
  q.dirty = true;
  assert(q.Take(t, rounds) == 1);
  rounds[0].row.scoring_deadline = t + 900ms;
  q.dirty                        = true;
  assert(q.Take(t + 800ms, rounds) == 1 && !q.Pending());

  // An old bucket can arrive within a tier or across a tier boundary.
  const auto& rally = rounds.front();
  assert(rally.BehindInGroup({2, 4, 5800, 10000}));
  assert(rally.BehindInGroup({1, 4, 100, 10000}));
  assert(!rally.BehindInGroup({2, 4, 5700, 10000}));
  assert(!rally.BehindInGroup({2, 4, 5600, 10000}));
  assert(!rally.BehindInGroup({3, 4, 9900, 10000}));

  // A collapsed drawer restore sees the same bucket as an individual card.
  event_follow::Observation stale{{2, 4, 5800, 10000}, event_follow::FinalReward::Pending, {}};
  stale.Reconcile(rally, 100, 200, t, false, true);
  assert(stale.standing.points_to_next == 5700);
  stale.standing.points_to_next = 5800;
  stale.Reconcile(rally, 100, 200, t, false);
  assert(stale.standing.points_to_next == 5800);
  stale.Reconcile(rally, 300, 400, t, false, true);
  assert(stale.standing.points_to_next == 5800);

  auto board          = rally;
  board.row.type      = "SLB";
  board.row.placement = event_leaderboard::Placement{2, 500, 100};
  assert(board.KeepPlacement({1, 500}, true));
  assert(board.KeepPlacement({2, 500, 50}, true));
  assert(board.KeepPlacement({3, 490}, true));
  assert(!board.KeepPlacement({1, 510}, true));
  assert(!board.KeepPlacement({1, 500}, false));
  assert(!board.KeepPlacement({0, 0}, false));
  q.Miss(board, t);
  assert(board.retry_progress && board.KeepPlacement({}, false));
  assert(board.KeepPlacement({{}, 500}, true));
  assert(board.KeepPlacement({2, {}}, false));
  assert(!board.KeepPlacement({3, 490}, false));

  // Only the failed row gets a second local read. No third read without a new signal.
  q                              = {};
  rounds[0].row.scoring_deadline = t + 1h;
  q.Miss(rounds[0], t);
  assert(rally.retry_progress && q.Pending());
  assert(!q.TakeRetry(t + 249ms));
  assert(q.TakeRetry(t + 250ms) && !q.Pending());
  assert(!q.TakeRetry(t + 2s));
  q.Miss(rounds[0], t);
  q.dirty = true;
  assert(q.Take(t + 50ms, rounds) == 1 && !q.TakeRetry(t + 250ms));
  rounds[0].row.scoring_deadline = t + 150ms;
  q.Miss(rounds[0], t);
  assert(q.TakeRetry(t + 1ms));
  q.Miss(rounds[0], t + 150ms);
  assert(!q.Pending());

  Visit v;
  assert(v.Observe("map", "events", t) && v.number == 0 && v.tab == "unknown");
  assert(!v.Observe("map", "season", t) && v.SinceExit(t) == -1);
  assert(v.Observe("unknown", "events", t) && !v.inside);
  assert(v.Observe("hub", "season", t) && v.number == 1 && v.inside);
  assert(!v.Observe("hub", "season", t));
  assert(v.Observe("hub", "events", t) && v.tab == "events" && v.number == 1);
  assert(v.Observe("unknown", "events", t) && v.inside && v.SinceExit(t) == -1);
  assert(v.Observe("selection", "unknown", t) && v.number == 1);
  assert(v.Observe("leaderboard", "events", t) && v.tab == "unknown" && v.number == 1);
  assert(v.Observe("map", "events", t + 1s) && v.SinceExit(t + 1500ms) == 500);
  assert(v.Observe("other", "unknown", t + 2s) && v.SinceExit(t + 3s) == 2000);
  assert(v.Observe("detail", "unknown", t + 5s) && v.number == 2 && v.SinceExit(t + 6s) == -1);
  v = {};
  assert(v.Observe("map", "unknown", t + 8s) && v.number == 0 && v.SinceExit(t + 9s) == -1);
}
