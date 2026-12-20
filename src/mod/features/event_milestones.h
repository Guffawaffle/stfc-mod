#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace event_milestones
{
struct Standing {
  int32_t reached;
  int32_t total;
  int64_t points_to_next;
  int64_t milestone_span = 0; // Distance between the last earned tier (or zero) and the next one.
};

struct Progress : Standing {
  int32_t first;
};

// EventModel.Tiers runs from the highest threshold to the lowest. The client compares whole points.
// Cards also show progress toward the first milestone, before there is anything to collect.
inline std::optional<Standing> Measure(std::span<const int64_t> thresholds, double score)
{
  if (thresholds.empty() || !std::in_range<int32_t>(thresholds.size()) || !(score >= 0 && score < 0x1p63))
    return {};

  const auto points    = static_cast<int64_t>(score);
  int32_t    reached   = 0;
  int64_t    next      = 0;
  int64_t    previous  = 0;
  for (const auto target : thresholds) {
    if (target <= 0 || (previous && target >= previous))
      return {};
    previous = target;
    if (points >= target)
      ++reached;
    else
      next = target;
  }
  const auto total = static_cast<int32_t>(thresholds.size());
  if (!next)
    return Standing{reached, total, 0};
  // The first earned threshold in descending order is the start of the active segment.
  const auto baseline = reached ? thresholds[total - reached] : 0;
  return Standing{reached, total, next - points, next - baseline};
}

// One popup contains the unclaimed suffix of the earned milestones for this event.
inline std::optional<Progress> Resolve(const Standing& standing, int32_t claimed)
{
  if (claimed < 1 || claimed > standing.reached)
    return {};
  return Progress{standing, standing.reached - claimed + 1};
}
} // namespace event_milestones
