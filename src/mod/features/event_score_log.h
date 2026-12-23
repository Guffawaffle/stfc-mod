#pragma once

#include "event_leaderboard.h"
#include "event_scores.h"

#include <format>
#include <map>
#include <string>
#include <utility>

namespace event_scores
{
// Only the diagnostic listener suppresses repeats. Other consumers still receive every observation.
class ScoreLog
{
public:
  void Observe(const Score& score, auto report)
  {
    const auto [it, inserted] = last_.try_emplace(score.Key(), score.points);
    std::optional<double> previous;
    if (!inserted) {
      if (it->second == score.points)
        return;
      previous = std::exchange(it->second, score.points);
    } else if (last_.size() > kHistoryLimit) {
      last_.erase(last_.begin());
    }
    report(previous);
  }

  void Reset()
  {
    if (!last_.empty())
      last_.clear();
  }

private:
  // Bound only the opt-in diagnostic history across long sessions, never event delivery.
  static constexpr size_t           kHistoryLimit = 512;
  std::map<Score::RoundKey, double> last_;
};

// The tracker already owns the previous accepted placement. A missing gap is different from a tie.
inline std::string PlacementDelta(const event_leaderboard::Placement& before, const event_leaderboard::Placement& after)
{
  if (before == after)
    return {};
  const auto value = [](auto n) { return n ? std::to_string(*n) : "?"; };
  return std::format("score={}->{} rank={}->{} gap={}->{}", value(before.score), value(after.score),
                     value(before.position), value(after.position), value(before.gap), value(after.gap));
}
} // namespace event_scores
