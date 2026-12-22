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
  assert(score.SameRound(*last) && score.points == last->points && score.origin == last->origin);
}

template <size_t... I> void Register(std::index_sequence<I...>)
{
  (assert(source.Subscribe({Receive<I>, [] { return active; }})), ...);
}
} // namespace

int main()
{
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
  assert(!last->SameRound(other));
  other.native_id.reset();
  assert(!last->SameRound(other));
  other.native_id = -42;
  ++other.end;
  assert(!last->SameRound(other));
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
