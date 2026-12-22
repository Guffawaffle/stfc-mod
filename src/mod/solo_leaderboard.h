#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

enum class EventTrackerSlbTarget { kLeader, kNext };

namespace solo_leaderboard
{
struct Placement {
  std::optional<int32_t> position{};
  std::optional<int64_t> score{};
  std::optional<int64_t> gap{}; // Zero means the target has the same score.
  EventTrackerSlbTarget  target                             = EventTrackerSlbTarget::kLeader;
  bool                   operator==(const Placement&) const = default;
};

// A rounded decimal or a double too large to distinguish adjacent points could manufacture a tie.
inline std::optional<int64_t> WholePoints(double score)
{
  if (!(score >= 0 && score < 0x1p53) || std::trunc(score) != score)
    return {};
  return static_cast<int64_t>(score);
}

struct Participant {
  std::optional<int32_t> position{};
  std::optional<int64_t> score{};
  bool                   self = false;
};

struct Gaps {
  std::optional<int64_t> leader{}, next{};

  std::optional<int64_t> For(EventTrackerSlbTarget target) const
  { return target == EventTrackerSlbTarget::kLeader ? leader : next; }
};

// Compare positions in one response. The list need not be sorted, and the endpoint's saved local player
// can outlive its list. Require that exact member with the same placement and score as the live event.
inline Gaps Compare(const Placement& local, int32_t count, auto read)
{
  if (!local.position || *local.position <= 1 || !local.score || *local.score < 0)
    return {};
  Gaps       gaps;
  bool       found = false, seen_leader = false, seen_next = false;
  const auto capture = [&](const Participant& row, bool& seen, std::optional<int64_t>& gap) {
    if (seen || !row.score || *row.score < *local.score)
      gap.reset();
    else
      gap = *row.score - *local.score;
    seen = true;
  };
  for (int32_t i = 0; i < count; ++i) {
    const auto row = read(i);
    if (!row.position)
      return {};
    if (row.self) {
      if (found || row.position != local.position || row.score != local.score)
        return {};
      found = true;
    } else if (row.position == local.position) {
      return {}; // Shared placement has no unique neighbor.
    }
    // In second place both controls legitimately compare against the same player.
    if (*row.position == 1)
      capture(row, seen_leader, gaps.leader);
    if (*row.position == *local.position - 1)
      capture(row, seen_next, gaps.next);
  }
  return found ? gaps : Gaps{};
}

inline std::string Grouped(int64_t value)
{
  auto text = std::to_string(value);
  for (size_t i = text.size(); i > 3; i -= 3)
    text.insert(i - 3, 1, ',');
  return text;
}

// The HUD draws #N separately. A missing observation must not turn into an unranked player or a zero score.
inline std::string Progress(const Placement& placement)
{
  if (placement.position == 0 && placement.score == 0)
    return "Unranked";
  if (!placement.score || (!placement.position && placement.score == 0))
    return placement.position == 1 ? "First place" : "";
  auto text = Grouped(*placement.score) + (*placement.score == 1 ? " pt" : " pts");
  if (placement.position == 1)
    return text + " · First place";
  if (placement.position && *placement.position > 1 && placement.gap) {
    text += *placement.gap == 0 ? " · Tied with #" : " · " + Grouped(*placement.gap) + " to #";
    text += placement.target == EventTrackerSlbTarget::kLeader ? "1" : Grouped(*placement.position - 1);
  }
  return text;
}
} // namespace solo_leaderboard
