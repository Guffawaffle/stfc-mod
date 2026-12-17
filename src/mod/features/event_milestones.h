#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace event_milestones
{
struct Progress {
  int32_t first;
  int32_t reached;
  int32_t total;
  int64_t points_to_next;
};

// EventModel.Tiers runs from the highest threshold to the lowest. The client compares whole points.
// One popup contains the unclaimed suffix of the earned milestones for this event.
inline std::optional<Progress> Resolve(std::span<const int64_t> thresholds, double score, int32_t claimed)
{
  if (thresholds.size() < 2 || !std::in_range<int32_t>(thresholds.size()) || claimed < 1
      || !(score >= 0 && score < 0x1p63))
    return {};

  const auto points    = static_cast<int64_t>(score);
  int32_t    reached   = 0;
  int64_t    remaining = 0;
  int64_t    previous  = 0;
  for (const auto target : thresholds) {
    if (target <= 0 || (previous && target >= previous))
      return {};
    previous = target;
    if (points >= target)
      ++reached;
    else
      remaining = target - points;
  }
  if (claimed > reached)
    return {};
  return Progress{reached - claimed + 1, reached, static_cast<int32_t>(thresholds.size()), remaining};
}
} // namespace event_milestones
