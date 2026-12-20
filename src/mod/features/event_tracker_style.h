#pragma once

#include <cstddef>
#include <cstdint>

enum class EventTrackerStyle { kCompact, kDetailed, kSlim, kGrouped };
enum class EventTrackerSkin { kDefault, kMjHat, kQuasel };
enum class EventTrackerLabels { kText, kBadge, kStripe };

namespace event_tracker
{
// The drawer's right edge includes the arrow. Stay under the tiles in the same canvas units.
inline constexpr float kWidth = 342, kDrawerInset = 46, kFooterHeight = 38, kPadding = 4;
inline constexpr float kGroupClock = 24, kGroupTitleX = 64, kGroupGap = 10;

// All coordinates are local to one row. Keep the timer independent of title measurement.
struct Cell {
  float x, y, width, height;
};

struct Layout {
  Cell  type, title, count, points, timer;
  float height;
};

struct GroupTag {
  Cell edge, fill, text;
};

constexpr GroupTag ArrangeGroupTag(EventTrackerLabels labels)
{
  constexpr Cell slot{9, 3, kGroupTitleX - 13, 22};
  if (labels == EventTrackerLabels::kBadge)
    return {slot,
            {slot.x + 1, slot.y + 1, slot.width - 2, slot.height - 2},
            {slot.x + 2, slot.y, slot.width - 4, slot.height}};
  if (labels == EventTrackerLabels::kStripe) {
    const Cell fill{slot.x + 3, slot.y, slot.width - 3, slot.height};
    return {{slot.x, slot.y, 3, slot.height}, fill, fill};
  }
  return {{}, {}, slot};
}

struct GroupLines {
  Cell divider, rail, upper_left, upper_right, lower_left, lower_right;
};

constexpr GroupLines ArrangeGroupLines(const Layout& cells, bool first, bool last, bool divider)
{
  const auto& clock = cells.timer;
  const float left  = first ? 10 : kGroupTitleX;
  const float start = first ? cells.type.y + cells.type.height + 2 : 0;
  const float end   = last ? cells.height - clock.height - 6 : cells.height;
  GroupLines  lines{};
  if (divider)
    lines.divider = {left, 0, kWidth - 10 - left, 1};
  if (!first || !last)
    lines.rail = {cells.type.x + (cells.type.width - 1) / 2, start, 1, end - start};
  if (clock.height > 0) {
    // Leave the rail uninterrupted when one type spans more than one countdown.
    const float x     = last ? 10 : kGroupTitleX;
    const float y     = clock.y + clock.height / 2;
    const float right = clock.x + clock.width;
    lines.upper_left  = {x, y - 3, clock.x - x, 2};
    lines.upper_right = {right, y - 3, kWidth - 10 - right, 2};
    lines.lower_left  = {x, y + 2, clock.x - x, 1};
    lines.lower_right = {right, y + 2, kWidth - 10 - right, 1};
  }
  return lines;
}

constexpr Layout Arrange(EventTrackerStyle style, bool wrap, bool ready, int32_t daily_target = 0,
                         bool group_timer = true, float group_count = 44)
{
  const float extra = wrap ? 20 : 0;
  // Size for the full fraction at completion, so scoring never moves the title or timer.
  const float wider = daily_target >= 1000000 ? 108 : daily_target >= 100 ? 56 : 0;
  const float tag   = daily_target > 0 ? 12 : 0;
  const float right = kWidth - (style == EventTrackerStyle::kDetailed ? 12 : 10);
  switch (style) {
    case EventTrackerStyle::kGrouped: {
      // Use one column for the page. Even a pair of ten-digit counts must leave room for progress.
      const float count  = group_count > 0 ? (group_count < 164 ? group_count : 164) : 44;
      const float points = kGroupTitleX + count + kGroupGap;
      const float height = 46 + extra;
      const Cell  clock  = group_timer ? Cell{(kWidth - 90) / 2, height, 90, kGroupClock} : Cell{};
      return {ArrangeGroupTag(EventTrackerLabels::kText).text,
              {kGroupTitleX, 2, right - kGroupTitleX, 22 + extra},
              {kGroupTitleX, 24 + extra, count, 20},
              {points, 24 + extra, right - points, 20},
              clock,
              height + clock.height};
    }
    case EventTrackerStyle::kDetailed: {
      const float count = right - 54 - wider;
      return {{12, 47 + extra, 148, 20},        {12, 5, count - 18, 22 + extra},    {count, 5, 54 + wider, 22},
              {12, 27 + extra, right - 12, 20}, {164, 47 + extra, right - 164, 20}, 73 + extra};
    }
    case EventTrackerStyle::kSlim: {
      const float title = 48 + tag;
      // In Slim the claim status takes the place of both the count and the clock.
      if (ready)
        return {{8, 0, 34 + tag, 32 + extra},
                {title, 0, right - 112 - 4 - title, 32 + extra},
                {},
                {right - 112, 0, 112, 32 + extra},
                {},
                32 + extra};
      const float timer = right - 77;
      const float count = timer - 3 - 48 - wider;
      return {{8, 0, 34 + tag, 32 + extra},       {title, 0, count - 3 - title, 32 + extra},
              {count, 0, 48 + wider, 32 + extra}, {},
              {timer, 0, 77, 32 + extra},         32 + extra};
    }
    default: {
      const float timer = right - 90;
      return {{6, 5, 48, 22},
              {60, 5, right - 60, 22 + extra},
              {6, 27 + extra, 48 + wider, 20},
              {60 + wider, 27 + extra, timer - 4 - 60 - wider, 20},
              {timer, 27 + extra, 90, 20},
              52 + extra};
    }
  }
}

// Reserve space for paging only if the requested rows would leave another page.
constexpr size_t PageSize(EventTrackerStyle style, size_t requested, size_t total, float available,
                          size_t timed_groups = 0)
{
  size_t rows = requested < total ? requested : total;
  // One page can have at most one countdown per distinct deadline and one per visible item.
  const float normal = Arrange(style, false, false, 0, false).height;
  while (rows > 1) {
    const size_t clocks = style == EventTrackerStyle::kGrouped ? (rows < timed_groups ? rows : timed_groups) : 0;
    if (rows * normal + clocks * kGroupClock + 2 * kPadding + (rows < total ? kFooterHeight : 0) <= available)
      break;
    --rows;
  }
  return rows;
}
} // namespace event_tracker
