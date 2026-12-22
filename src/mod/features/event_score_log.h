#pragma once

#include "event_scores.h"
#include "solo_leaderboard.h"

#include <format>
#include <string>
#include <unordered_map>

namespace event_scores
{
// Only the diagnostic listener suppresses repeats. Other consumers still receive every observation.
class ScoreLog
{
public:
  void Observe(const Score& score, auto report)
  {
    const auto [it, inserted]  = last_.try_emplace(score.id, score);
    auto&                 last = it->second;
    std::optional<double> previous;
    if (!inserted && last.SameRound(score)) {
      if (last.points == score.points)
        return;
      previous = last.points;
    }
    if (!inserted)
      last = score;
    report(previous);
  }

  void Reset()
  {
    if (!last_.empty())
      last_.clear();
  }

private:
  std::unordered_map<std::string, Score> last_;
};

// The tracker already owns the previous accepted placement. A missing gap is different from a tie.
inline std::string PlacementDelta(const solo_leaderboard::Placement& before, const solo_leaderboard::Placement& after)
{
  if (before == after)
    return {};
  const auto value = [](auto n) { return n ? std::to_string(*n) : "?"; };
  return std::format("score={}->{} rank={}->{} gap={}->{}", value(before.score), value(after.score),
                     value(before.position), value(after.position), value(before.gap), value(after.gap));
}
} // namespace event_scores
