#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace event_milestones
{
// Cards can show up to six tiers. Longer series still use every threshold to calculate the numeric progress.
using Spans = std::array<int64_t, 6>;

struct Standing {
  int32_t reached;
  int32_t total;
  int64_t points_to_next;
  int64_t milestone_span = 0; // Distance between the last earned tier (or zero) and the next one.
  Spans   milestone_spans{};  // Additional points for each tier in earning order, including completed tiers.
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

  const auto points = static_cast<int64_t>(score);
  Standing   result{0, static_cast<int32_t>(thresholds.size()), 0};
  int64_t    previous = 0;
  for (size_t i = 0; i < thresholds.size(); ++i) {
    const auto target = thresholds[thresholds.size() - 1 - i];
    if (target <= previous)
      return {};
    const auto span = target - previous;
    if (thresholds.size() <= result.milestone_spans.size())
      result.milestone_spans[i] = span;
    if (points >= target)
      ++result.reached;
    else if (!result.points_to_next) {
      result.points_to_next = target - points;
      result.milestone_span = span;
    }
    previous = target;
  }
  return result;
}

// One popup contains the unclaimed suffix of the earned milestones for this event.
inline std::optional<Progress> Resolve(const Standing& standing, int32_t claimed)
{
  if (claimed < 1 || claimed > standing.reached)
    return {};
  return Progress{standing, standing.reached - claimed + 1};
}
} // namespace event_milestones
