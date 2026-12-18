#pragma once

#include <cstddef>
#include <cstdint>

enum class EventTrackerStyle { kCompact, kDetailed, kSlim };
enum class EventTrackerSkin { kDefault, kMjHat };

namespace event_tracker
{
inline constexpr float kWidth = 360, kFooterHeight = 38, kPadding = 4;

// All coordinates are local to one 360-unit row. Keep the timer independent of title measurement.
struct Cell {
  float x, y, width, height;
};

struct Layout {
  Cell  type, title, count, points, timer;
  float height;
};

constexpr Layout Arrange(EventTrackerStyle style, bool wrap, bool ready, int32_t daily_target = 0)
{
  const float extra = wrap ? 20 : 0;
  // Size for the full fraction at completion, so scoring never moves the title or timer.
  const float wider = daily_target >= 1000000 ? 108 : daily_target >= 100 ? 56 : 0;
  const float tag   = daily_target > 0 ? 12 : 0;
  switch (style) {
    case EventTrackerStyle::kDetailed:
      return {{12, 47 + extra, 148, 20}, {12, 5, 276 - wider, 22 + extra}, {294 - wider, 5, 54 + wider, 22},
              {12, 27 + extra, 336, 20}, {164, 47 + extra, 184, 20},       73 + extra};
    case EventTrackerStyle::kSlim:
      // In Slim the claim status takes the place of both the count and the clock.
      if (ready)
        return {{8, 0, 34 + tag, 32 + extra},
                {48 + tag, 0, 186 - tag, 32 + extra},
                {},
                {238, 0, 112, 32 + extra},
                {},
                32 + extra};
      return {{8, 0, 34 + tag, 32 + extra},
              {48 + tag, 0, 171 - wider - tag, 32 + extra},
              {222 - wider, 0, 48 + wider, 32 + extra},
              {},
              {273, 0, 77, 32 + extra},
              32 + extra};
    default:
      return {{6, 5, 48, 22},
              {60, 5, 290, 22 + extra},
              {6, 27 + extra, 48 + wider, 20},
              {60 + wider, 27 + extra, 196 - wider, 20},
              {260, 27 + extra, 90, 20},
              52 + extra};
  }
}

// Reserve space for paging only if the requested rows would leave another page.
constexpr size_t PageSize(EventTrackerStyle style, size_t requested, size_t total, float available)
{
  size_t rows = requested < total ? requested : total;
  while (rows > 1
         && rows * Arrange(style, false, false).height + 2 * kPadding + (rows < total ? kFooterHeight : 0) > available)
    --rows;
  return rows;
}
} // namespace event_tracker
