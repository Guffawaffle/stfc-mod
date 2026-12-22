// Local fixture: zig c++ -std=c++23 -Isrc/mod tests/solo_leaderboard_test.cc -o solo_leaderboard_test
#include "solo_leaderboard.h"

#include <cassert>
#include <initializer_list>
#include <limits>

using namespace solo_leaderboard;

static void CheckComparisons()
{
  const Placement   current{26, 520'600};
  const Participant mine{26, 520'600, true};
  const Participant above{25, 521'250};
  const auto        gap = [&](std::initializer_list<Participant> rows) {
    return Gap(current, static_cast<int32_t>(rows.size()), [&](int32_t i) { return rows.begin()[i]; });
  };

  assert(gap({mine, {21, 550'000}, above}) == 650);
  assert(gap({{25, 520'600}, mine}) == 0);
  assert(gap({above, mine}) == 650);
  assert(!gap({}));
  assert(!gap({mine, {24, 535'000}}));        // No immediate predecessor.
  assert(!gap({above, {26, 520'600}}));       // Same numbers, but the game's local row isn't present.
  assert(!gap({above, {26, 520'599, true}})); // New score.
  assert(!gap({above, {27, 520'600, true}})); // New place.
  assert(!gap({above, mine, {26, 520'600}})); // Shared placement.
  assert(!gap({above, mine, {25, 522'000}})); // Ambiguous predecessor.
  assert(!gap({mine, {25, 501'000}}));        // Inconsistent order.
  assert(!gap({mine, {25}}));                 // Missing score.
  assert(!gap({above, {}, mine}));            // Unreadable list member.
  assert(!gap({above, mine, mine}));

  for (const Placement player : {Placement{}, Placement{0, 0}, Placement{1, 73}, Placement{2}})
    assert(!Gap(player, 1, [](int32_t) -> Participant {
      assert(false); // Nothing to compare, don't read the list.
      return {};
    }));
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

  assert(Progress({26, 520'600, 650}) == "520,600 pts · 650 to #25");
  assert(Progress({26, 520'600, 0}) == "520,600 pts · Tied with #25");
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
