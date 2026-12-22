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
  std::optional<int64_t> gap{}; // Zero means the player above has the same score.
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

// Compare positions in one response. The list need not be sorted, and the endpoint's saved local player
// can outlive its list. Require that exact member with the same placement and score as the live event.
inline std::optional<int64_t> Gap(const Placement& local, int32_t count, auto read)
{
  if (!local.position || *local.position <= 1 || !local.score)
    return {};
  bool                   found = false;
  std::optional<int64_t> gap;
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
    } else if (*row.position == *local.position - 1) {
      if (gap || !row.score || *row.score < *local.score)
        return {};
      gap = *row.score - *local.score;
    }
  }
  return found ? gap : std::nullopt;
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
    text += Grouped(*placement.position - 1);
  }
  return text;
}
} // namespace solo_leaderboard
