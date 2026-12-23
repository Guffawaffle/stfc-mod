#include "features/event_score_log.h"
#include "features/event_scores.h"

#include <array>
#include <cassert>
#include <cstddef>
#include <optional>
#include <utility>

namespace
{
using event_scores::Origin;
using event_scores::Score;

game_data::Source<Score> source;
bool                     active = false;
std::array<int, 20>      received{};
std::optional<Score>     last;
game_data::Source<int>   nested;
int                      delivery_order = 0;

void LateListener(const Score&)
{ assert(false); }

template <size_t I> void Receive(const Score& score)
{
  if constexpr (I == 0) {
    // A callback must not be able to invalidate the current listener list.
    assert(!source.Subscribe({LateListener}));
    last = score;
  }
  ++received[I];
  assert(score.Key() == last->Key() && score.points == last->points && score.origin == last->origin);
}

template <size_t... I> void Register(std::index_sequence<I...>)
{
  (assert(source.Subscribe({Receive<I>, [] { return active; }})), ...);
}

void CheckScoreLog()
{
  event_scores::ScoreLog             log;
  std::vector<std::optional<double>> previous;
  auto                               record = [&](std::optional<double> value) { previous.push_back(value); };
  Score                              score{"rally", 100, 200, -42, 0, Origin::Group};
  log.Observe(score, record);
  score.origin = Origin::Notification;
  log.Observe(score, record);
  assert(previous.size() == 1 && !previous.back());

  score.points = 15000;
  log.Observe(score, record);
  score.origin = Origin::Cache;
  log.Observe(score, record);
  assert(previous.size() == 2 && previous.back() == 0);
  // Independent events, downward corrections, and a new round at the same score.
  log.Observe({"another", 100, 200, -43, 15000, Origin::Group}, record);
  score.points = 14000;
  log.Observe(score, record);
  assert(previous.size() == 4 && previous.back() == 15000);
  score.native_id = -41;
  log.Observe(score, record);
  assert(previous.size() == 5 && !previous.back());
  score.start = 200;
  score.end   = 300;
  log.Observe(score, record);
  assert(previous.size() == 6 && !previous.back());
  // A delayed notification from another round must not replace this round's baseline.
  auto earlier  = score;
  earlier.start = 100;
  earlier.end   = 200;
  log.Observe(earlier, record);
  log.Observe(score, record);
  log.Observe(earlier, record);
  assert(previous.size() == 6);
  score.points += 100;
  log.Observe(score, record);
  assert(previous.size() == 7 && previous.back() == 14000);
  log.Reset();
  log.Observe(score, record);
  assert(previous.size() == 8 && !previous.back());

  using event_scores::PlacementDelta;
  const event_leaderboard::Placement before{11, 5000, 45000}, after{11, 20000, 30000};
  assert(PlacementDelta(before, before).empty());
  assert(PlacementDelta(before, after) == "score=5000->20000 rank=11->11 gap=45000->30000");
  assert(PlacementDelta(after, {10, after.score, after.gap}).contains("rank=11->10"));
  assert(PlacementDelta(after, {11, after.score, 30005}).contains("gap=30000->30005"));
  assert(PlacementDelta({2, 100, {}}, {2, 100, 0}).contains("gap=?->0"));
  assert(PlacementDelta({2, 100, 0}, {2, 100, {}}).contains("gap=0->?"));
}
} // namespace

int main()
{
  CheckScoreLog();
  int  reads = 0;
  auto read  = [&]() -> std::optional<Score> {
    ++reads;
    return Score{"rally", 100, 200, -42, 5100, Origin::Notification};
  };
  assert(!source.Subscribe({nullptr}));
  source.Publish(read);
  assert(reads == 0);
  Register(std::make_index_sequence<received.size()>{});
  assert(!source.Subscribe({Receive<0>}));
  assert(!source.Active());
  source.Publish(read);
  {
    game_data::Source<Score>::Batch outer(source);
    assert(!outer.Active() && !source.Active());
    source.Publish(read);
  }
  assert(reads == 0 && !last);

  active = true;
  assert(source.Active());
  source.Publish([&]() -> std::optional<Score> {
    ++reads;
    return {};
  });
  assert(reads == 1 && !last);

  // A tracker reads the score before the other 20 consumers. All share the same read.
  game_data::Field<std::optional<Score>> field;
  const auto&                            tracked = field.Read(read);
  assert(tracked && tracked->points == 5100);
  source.Publish([&] { return field.Read(read); });
  assert(reads == 2 && last->points == 5100);
  auto other      = *last;
  other.native_id = -41;
  assert(last->Key() != other.Key());
  other.native_id.reset();
  assert(last->Key() != other.Key());
  other.native_id = -42;
  ++other.end;
  assert(last->Key() != other.Key());
  for (auto calls : received)
    assert(calls == 1);

  // Subsequent updates and reused IDs cannot inherit data from the previous observation.
  source.Publish([] { return std::optional{Score{"rally", 100, 200, -42, 5200, Origin::Cache}}; });
  assert(last->points == 5200 && last->origin == Origin::Cache);
  source.Publish([] { return std::optional{Score{"rally", 200, 300, {}, 0, Origin::Group}}; });
  assert(last->start == 200 && last->points == 0);
  for (auto calls : received)
    assert(calls == 3);

  game_data::Field<std::optional<int>> missing;
  int                                  attempts = 0;
  for (size_t i = 0; i < received.size(); ++i)
    assert(!missing.Read([&]() -> std::optional<int> {
      ++attempts;
      return {};
    }));
  assert(attempts == 1);

  // A second type uses the same subscription mechanism. Nested deliveries cannot
  // replace the older snapshot while another listener is still waiting for it.
  assert(nested.Subscribe({[](const int& value) {
    if (value == 1)
      nested.Publish([] { return std::optional{2}; });
    assert(!nested.Subscribe({[](const int&) { assert(false); }}));
  }}));
  assert(nested.Subscribe({[](const int&) { assert(false); }, [] { return false; }}));
  assert(nested.Subscribe({[](const int& value) { delivery_order = delivery_order * 10 + value; }}));
  nested.Publish([] { return std::optional{1}; });
  assert(delivery_order == 12);
  assert(nested.Subscribe({[](const int&) {}}));

  // No callbacks inside a group or cache traversal, even for a nested delivery.
  static game_data::Source<int> batched;
  static std::vector<int>       delivered;
  static bool                   walking = false;
  assert(batched.Subscribe({[](const int&) { throw 1; }}));
  assert(batched.Subscribe({[](const int&) { assert(false); }, []() -> bool { throw 2; }}));
  assert(batched.Subscribe({[](const int& value) {
    assert(!walking);
    if (value == 1)
      batched.Publish([] { return std::optional{3}; });
    if (value == 4) {
      batched.Reset();
      batched.Publish([] { return std::optional{6}; });
    }
  }}));
  assert(batched.Subscribe({[](const int& value) { delivered.push_back(value); }}));
  {
    game_data::Source<int>::Batch batch(batched);
    walking = true;
    batch.Publish([] { return std::optional{1}; });
    batch.Publish([] { return std::optional{2}; });
    assert(delivered.empty());
    walking = false;
  }
  assert((delivered == std::vector<int>{1, 2, 3}));
  {
    game_data::Source<int>::Batch batch(batched);
    batch.Publish([] { return std::optional{4}; });
    batch.Publish([] { return std::optional{5}; });
  }
  // Reset in a listener cancels both the rest of the old delivery and waiting samples.
  assert((delivered == std::vector<int>{1, 2, 3, 6}));
  {
    game_data::Source<int>::Batch batch(batched);
    batch.Publish([] { return std::optional{7}; });
    batched.Reset();
    batch.Publish([] { return std::optional{8}; });
  }
  assert(delivered.back() == 6);
}
