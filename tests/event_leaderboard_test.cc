// Local fixture: zig c++ -std=c++23 -Isrc/mod tests/event_leaderboard_test.cc -o event_leaderboard_test
#include "event_leaderboard.h"

#include <cassert>
#include <initializer_list>
#include <limits>
#include <optional>

using namespace event_leaderboard;

static_assert(IsStandings(RankingFetchType::TopPlayers));
static_assert(IsStandings(RankingFetchType::PeerPlayers));
static_assert(!IsStandings(RankingFetchType::AllianceMembers));
static_assert(!IsStandings(RankingFetchType::Unknown));

static void CheckGaps(const Placement& current, std::initializer_list<Participant> rows,
                      std::optional<int64_t> leader = {})
{
  const auto gaps = Compare(current, static_cast<int32_t>(rows.size()), [&](int32_t i) { return rows.begin()[i]; });
  assert(gaps.leader == leader);
}

static void CheckComparisons()
{
  const Placement   current{26, 520'600};
  const Participant mine{26, 520'600, true};
  const Participant above{25, 521'250};
  const Participant first{1, 600'000};
  assert(LeaderGap(current, first) == 79'400);
  assert(LeaderGap(current, {1, 520'600}) == 0);
  assert(LeaderGap({26, 0}, first) == 600'000);
  assert(!LeaderGap(current, {}));
  assert(!LeaderGap(current, above));
  assert(!LeaderGap(current, {1}));
  assert(!LeaderGap(current, {1, 520'599}));
  assert(!LeaderGap(current, {1, 600'000, true}));
  assert(!LeaderGap({26, -1}, first));

  CheckGaps(current, {mine, {21, 550'000}, above, first}, 79'400);
  CheckGaps(current, {{25, 520'600}, mine, first}, 79'400);
  CheckGaps(current, {{1, 520'600}, mine, {25, 520'600}}, 0);

  // Peer scores cannot stand in for a missing, ambiguous or inconsistent leader.
  CheckGaps(current, {above, mine});
  CheckGaps(current, {first, mine, {24, 535'000}}, 79'400);
  CheckGaps(current, {mine, {24, 535'000}});
  CheckGaps(current, {first, above, mine, {25, 522'000}}, 79'400);
  CheckGaps(current, {first, above, mine, {1, 610'000}});
  CheckGaps(current, {{1, 520'600}, mine, first}); // Duplicate after a tie.
  CheckGaps(current, {{1}, mine, first});
  CheckGaps(current, {mine, {25, 501'000}, first}, 79'400);
  CheckGaps(current, {mine, {1, 501'000}, above});
  CheckGaps(current, {mine, {25}, first}, 79'400);
  CheckGaps(current, {mine, {1}, above});

  const Placement   second{2, 520'600};
  const Participant runner_up{2, 520'600, true};
  CheckGaps(second, {first, runner_up}, 79'400);
  CheckGaps(second, {runner_up, {1, 520'600}}, 0);
  CheckGaps(second, {runner_up, first, {1, 610'000}});

  CheckGaps(current, {});
  CheckGaps(current, {first, above, {26, 520'600}});       // Same numbers, but no local member.
  CheckGaps(current, {first, above, {26, 520'599, true}}); // New score.
  CheckGaps(current, {first, above, {27, 520'600, true}}); // New place.
  CheckGaps(current, {first, above, mine, {26, 520'600}}); // Shared placement.
  CheckGaps(current, {first, above, mine, {}});            // Unreadable list member.
  CheckGaps(current, {first, above, mine, mine});

  for (const Placement player : {Placement{}, Placement{0, 0}, Placement{1, 73}, Placement{2}}) {
    assert(!LeaderGap(player, first));
    const auto gaps = Compare(player, 1, [](int32_t) -> Participant {
      assert(false); // Nothing to compare, don't read the list.
      return {};
    });
    assert(!gaps.leader);
  }
}

int main()
{
  assert(WholePoints(0) == 0);
  assert(WholePoints(4'000'000'000.0) == 4'000'000'000);
  assert(!WholePoints(-1));
  assert(!WholePoints(3.5));
  assert(!WholePoints(std::numeric_limits<double>::infinity()));
  assert(!WholePoints(std::numeric_limits<double>::quiet_NaN()));
  assert(!WholePoints(0x1p53));

  assert(Progress({26, 520'600, 79'400}) == "520,600 pts · 79,400 to #1");
  assert(Progress({26, 520'600, 0}) == "520,600 pts · Tied with #1");
  assert(Progress({26, 520'600}) == "520,600 pts");
  assert(Progress({50, 4'000'000'000}) == "4,000,000,000 pts");
  assert(Progress({1, 1}) == "1 pt · First place");
  assert(Progress({1}) == "First place");
  assert(Progress({0, 0}) == "Unranked");
  assert(Progress({27, 0}) == "0 pts");
  assert(Progress({std::nullopt, 12}) == "12 pts");
  assert(Progress({std::nullopt, 0}).empty());
  assert(Progress({0}).empty());
  assert(Progress({}).empty());
  CheckComparisons();
}
