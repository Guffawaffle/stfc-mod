// Local fixture: clang-cl /std:c++latest /EHsc /Isrc/mod tests/event_refresh_test.cc
#include "features/event_refresh.h"

#include <array>
#include <cassert>
#include <chrono>

static void ClaimChecks()
{
  using namespace event_refresh;
  using namespace event_follow;
  using namespace std::chrono_literals;
  const Clock::time_point t{10s};
  const Round ready{"strike", 100, t + 1h,
                    MakeRow("Strike", "SMS", "Ready to Claim", 200, FinalReward::Ready, {4, 4, 0}, {t + 1h, {}}, -42)};
  std::vector<Round> rounds{ready};
  Claims             claims;
  const auto         score      = [](const Round&) { return std::optional{event_milestones::Standing{4, 4, 0}}; };
  const auto         unexpected = [](const auto&...) {
    assert(false);
    return false;
  };

  // A late notification, a failed request, and an earlier popup page cannot complete a round.
  claims.Success(-42, t);
  assert(!claims.Pending());
  claims.Begin(rounds, -42, t, score);
  claims.Success(42, t);
  assert(!claims.Pending());
  ++rounds.front().start;
  claims.Prune(rounds, t);
  claims.Success(-42, t);
  assert(!claims.Pending());
  rounds.front() = ready;
  claims.Begin(rounds, -42, t, score);
  claims.Begin(rounds, -42, t, [](const auto&) { return std::optional{event_milestones::Standing{2, 4, 1}}; });
  claims.Success(-42, t);
  assert(!claims.Pending());

  // Two members of Claim All can settle independently. Only the stale model is read twice.
  auto pass           = ready;
  pass.id             = "pass";
  pass.row.type       = "BP";
  pass.row.details_id = 17;
  rounds.push_back(pass);
  claims.Begin(rounds, -42, t, score);
  claims.Begin(rounds, 17, t, score);
  claims.Success(-42, t);
  claims.Success(17, t);
  int        reads  = 0;
  const auto verify = [&](Round& round, const Claims::Request& request) {
    ++reads;
    if (round.id == "pass" && !request.retry)
      return false;
    return request.claim.Confirm(round, t);
  };
  claims.Refresh(rounds, t, verify);
  assert(reads == 2 && claims.Pending() && rounds[0].row.reward == FinalReward::Claimed);
  assert(rounds[1].row.reward == FinalReward::Ready);
  claims.Success(17, t + 50ms);
  claims.Refresh(rounds, t + 249ms, unexpected);
  claims.Refresh(rounds, t + 250ms, verify);
  assert(reads == 3 && !claims.Pending() && rounds[1].row.reward == FinalReward::Claimed);
  claims.Success(17, t + 1s);
  assert(!claims.Pending());

  // A new success is due immediately even while another event awaits its retry.
  rounds = {ready, pass};
  claims.Begin(rounds, 17, t, score);
  claims.Success(17, t);
  claims.Refresh(rounds, t, verify);
  claims.Prune(rounds, t + 5ms);
  claims.Begin(rounds, -42, t + 5ms, score);
  claims.Success(-42, t + 5ms);
  claims.Refresh(rounds, t + 5ms, verify);
  assert(reads == 5 && rounds[0].row.reward == FinalReward::Claimed && rounds[1].row.reward == FinalReward::Ready);
  claims.Refresh(rounds, t + 250ms, verify);
  assert(reads == 6 && !claims.Pending() && rounds[1].row.reward == FinalReward::Claimed);

  // Season Pass on macOS: submission, a 1–4 of 4 reward page, service success,
  // then a still-undecided list. Neither the page nor a full score alone is a receipt.
  const auto page      = *event_milestones::Resolve({4, 4, 0}, 4);
  const auto record    = [&] { claims.RecordPage(17, "pass", 100, 200, "BP", page); };
  const auto undecided = [&](Round& round, const Claims::Request& request) {
    assert(!request.Confirms(FinalReward::Ready) && !request.Confirms(FinalReward::Pending));
    assert(request.Confirms(FinalReward::Claimed));
    return request.Confirms(FinalReward::Unknown) && request.claim.Confirm(round, t);
  };
  rounds = {pass};
  claims.Begin(rounds, 17, t, score);
  record();
  assert(!claims.Pending());
  claims.Refresh(rounds, t, unexpected);
  assert(rounds[0].row.reward == FinalReward::Ready);
  claims.Success(17, t + 330ms);
  claims.Refresh(rounds, t + 330ms, undecided);
  assert(!claims.Pending() && rounds[0].row.reward == FinalReward::Claimed);

  // A new submission clears old page evidence. No partial page, other event,
  // reused ID, changed schedule or differing tier count may confirm this one.
  rounds = {pass};
  claims.Begin(rounds, 17, t, score);
  record();
  claims.Begin(rounds, 17, t, score);
  claims.RecordPage(-42, "pass", 100, 200, "BP", page);
  claims.RecordPage(17, "other", 100, 200, "BP", page);
  claims.RecordPage(17, "pass", 101, 200, "BP", page);
  claims.RecordPage(17, "pass", 100, 201, "BP", page);
  claims.RecordPage(17, "pass", 100, 200, "SMS", page);
  claims.RecordPage(17, "pass", 100, 200, "BP", *event_milestones::Resolve({2, 4, 1}, 2));
  claims.RecordPage(17, "pass", 100, 200, "BP", *event_milestones::Resolve({2, 2, 0}, 2));
  claims.Success(17, t);
  claims.Refresh(rounds, t, undecided);
  assert(claims.Pending() && rounds[0].row.reward == FinalReward::Ready);
  // Next can draw the last tier between the service callback and its retry.
  claims.RecordPage(17, "pass", 100, 200, "BP", *event_milestones::Resolve({4, 4, 0}, 1));
  claims.Refresh(rounds, t + 250ms, undecided);
  assert(!claims.Pending() && rounds[0].row.reward == FinalReward::Claimed);

  // A 1/1 follow needs the same confirmation even though its popup has no progress label.
  rounds = {ready};
  rounds[0].row.reached = rounds[0].row.total = 1;
  const event_milestones::Standing only{1, 1, 0};
  claims.Begin(rounds, -42, t, [&](const auto&) { return std::optional{only}; });
  claims.RecordPage(-42, "strike", 100, 200, "SMS", *event_milestones::Resolve(only, 1));
  claims.Success(-42, t);
  claims.Refresh(rounds, t, undecided);
  assert(!claims.Pending() && rounds[0].row.reward == FinalReward::Claimed);

  // An expired, replaced, already confirmed or ambiguous target never reaches the cache.
  const auto cancel = [&](auto change) {
    rounds = {ready};
    claims.Begin(rounds, -42, t, score);
    claims.Success(-42, t);
    assert(claims.Pending());
    change(rounds.front());
    claims.Refresh(rounds, t, unexpected);
    assert(!claims.Pending());
  };
  cancel([](auto& r) { ++r.start; });
  cancel([](auto& r) { ++r.row.end; });
  cancel([](auto& r) { ++r.row.total; });
  cancel([](auto& r) { r.row.type = "AMS"; });
  cancel([](auto& r) { r.row.details_id = 42; });
  cancel([](auto& r) { r.row.reward = FinalReward::Claimed; });
  cancel([&](auto& r) { r.expires = t; });
  cancel([&](auto&) { rounds.push_back(ready); });
  cancel([&](auto&) { rounds.clear(); });

  // No polling after an inconclusive retry, no reads for unsupported or ambiguous keys.
  rounds             = {ready};
  rounds[0].row.type = "AMS";
  claims.Begin(rounds, -42, t, score);
  claims.Success(-42, t);
  reads = 0;
  for (int i = 0; i < 1000; ++i)
    claims.Refresh(rounds, t + i * 16ms, [&](auto&...) {
      ++reads;
      return false;
    });
  assert(reads == 2 && !claims.Pending() && rounds[0].row.reward == FinalReward::Ready);
  rounds[0].row.type  = "SLB";
  const auto no_score = [](const auto&) -> std::optional<event_milestones::Standing> {
    assert(false);
    return {};
  };
  claims.Begin(rounds, -42, t, no_score);
  rounds = {ready, ready};
  claims.Begin(rounds, -42, t, no_score);
  rounds[1].row.details_id = 0;
  rounds[1].daily_event    = -42;
  claims.Begin(rounds, -42, t, no_score);
  claims.Begin(rounds, 0, t, no_score);
  claims.Success(-42, t);
  assert(!claims.Pending());
}

int main()
{
  ClaimChecks();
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
