#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace solo_leaderboard
{
struct Placement {
  std::optional<int32_t> position{};
  std::optional<int64_t> score{};
  std::optional<int64_t> gap{}; // Zero means a tie with the leader.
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
  std::optional<int64_t> leader{};
};

inline bool CanCompare(const Placement& local)
{ return local.position && *local.position > 1 && local.score && *local.score >= 0; }

// Both the event's TopPlayer and an explicit standings response must identify a valid first place.
inline std::optional<int64_t> LeaderGap(const Placement& local, const Participant& leader)
{
  if (!CanCompare(local) || leader.self || leader.position != 1 || !leader.score || *leader.score < *local.score)
    return {};
  return *leader.score - *local.score;
}

// Compare positions in one response. The list need not be sorted, and the endpoint's saved local player
// can outlive its list. Require that exact member with the same placement and score as the live event.
inline Gaps Compare(const Placement& local, int32_t count, auto read)
{
  if (!CanCompare(local))
    return {};
  Gaps gaps;
  bool found = false;
  for (int32_t i = 0; i < count; ++i) {
    const auto row = read(i);
    if (!row.position)
      return {};
    if (row.self) {
      if (found || row.position != local.position || row.score != local.score)
        return {};
      found = true;
    } else if (row.position == local.position) {
      return {}; // Ambiguous local placement.
    } else if (*row.position == 1) {
      if (gaps.leader)
        return {};
      gaps.leader = LeaderGap(local, row);
      if (!gaps.leader)
        return {};
    }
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
  if (placement.position && *placement.position > 1 && placement.gap)
    text += *placement.gap == 0 ? " · Tied with #1" : " · " + Grouped(*placement.gap) + " to #1";
  return text;
}
} // namespace solo_leaderboard
