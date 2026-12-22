#pragma once

#include "event_milestones.h"
#include "solo_leaderboard.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

enum class EventTrackerStyle { kCompact, kDetailed, kSlim, kGrouped, kCards };
enum class EventTrackerSkin { kDefault, kMjHat, kPhD };
enum class EventTrackerLabels { kText, kBadge, kStripe };
enum class EventTrackerStrip { kLine, kBand };
enum class EventTrackerPips { kEqual, kProportional, kFraction };
enum class EventTrackerTaskProgress { kBar, kCount };

namespace event_tracker
{
// The drawer's right edge includes the arrow. Stay under the tiles in the same canvas units.
inline constexpr float   kWidth = 342, kDrawerInset = 46, kFooterHeight = 38, kPadding = 4;
inline constexpr float   kGroupClock = 24, kGroupTitleX = 64, kGroupGap = 10;
inline constexpr float   kCardGap = 6, kCardClock = 20, kPipWidth = 60, kPipGap = 3;
inline constexpr int32_t kCardRadius = 9, kCardCap = kCardRadius + 1, kCardTabWidth = 78;
inline constexpr int32_t kBandGap = 3, kBandInset = kCardCap + kBandGap;
inline constexpr int32_t kTimerFontSize = 16;

// The PhD card body runs between the two end caps. All positions use HUD canvas units.
inline constexpr int kPhDWidth = 350, kPhDGap = 4, kPhDInset = kCardCap + kPhDGap;
inline constexpr int kPhDBody = kPhDWidth - 2 * kPhDInset, kPhDClockX = kPhDWidth - kPhDInset - kCardTabWidth;
inline constexpr int kPhDTitleX = kPhDInset + 69, kPhDGlow = 84;
constexpr bool       PhDCards(EventTrackerStyle style, EventTrackerSkin skin)
{ return style == EventTrackerStyle::kCards && skin == EventTrackerSkin::kPhD; }
inline constexpr int32_t kPanelPixels = static_cast<int32_t>(kWidth), kPanelSampleHeight = 2 * kCardCap + 2;
inline constexpr int32_t kMaxPips = event_milestones::Spans{}.size();

constexpr bool IsGrouped(EventTrackerStyle style)
{ return style == EventTrackerStyle::kGrouped || style == EventTrackerStyle::kCards; }

// Only change the rendered values. The player keeps their choices for the other skins.
constexpr void ApplyCardDesign(EventTrackerStyle style, EventTrackerSkin skin, EventTrackerLabels& labels,
                               EventTrackerStrip& strip, bool& rounded)
{
  if (PhDCards(style, skin)) {
    labels  = EventTrackerLabels::kStripe;
    strip   = EventTrackerStrip::kBand;
    rounded = false;
  }
}

struct PhDFlag {
  uint32_t bright, deep, tint;
};

constexpr PhDFlag FlagColors(std::string_view type)
{
  if (type == "SMS")
    return {0x52defb, 0x2fa0d2, 0x38bdf8};
  if (type == "DAILY")
    return {0x9ae3ac, 0x579869, 0x36ca67};
  if (type == "AMS")
    return {0xcbb8ff, 0x8467d0, 0xa78bfa};
  if (type == "SLB")
    return {0x7debd9, 0x2bbca7, 0x2dd4bf};
  if (type == "AT")
    return {0xb4d8c0, 0x5f8a6d, 0x7fb391};
  if (type == "TICKET")
    return {0x9fcbff, 0x4680cf, 0x60a5fa};
  return {0xd9deda, 0x6c7775, 0xc5d1c8};
}

constexpr float ClockSpace(EventTrackerStyle style)
{ return style == EventTrackerStyle::kCards ? kCardClock + kCardGap : kGroupClock; }

// All coordinates are local to one row. Keep the timer independent of title measurement.
struct Cell {
  float x, y, width, height;
};

struct Layout {
  Cell  type, title, count, points, timer;
  float height;
};

struct PipProgress {
  int32_t count, earned;
  int64_t span;
};

// A comparison uses the same single track as a task. A tie fills the track without changing the place.
constexpr PipProgress LeaderboardBar(const solo_leaderboard::Placement& place)
{
  if (!place.score || !place.gap || *place.gap < 0 || *place.score < 0 || *place.gap > INT64_MAX - *place.score)
    return {};
  return {1, *place.gap == 0 ? 1 : 0, *place.score + *place.gap};
}

// A bar occupies the count column. Keep the exact position just under the type tag on that row.
constexpr Cell LeaderboardRank(Cell count, bool phd_cards = false)
{
  return phd_cards ? Cell{kPhDInset + 5, count.y + 2, 56, count.height - 2}
                   : Cell{15, count.y + 2, kGroupTitleX - 20, count.height - 2};
}

// A task has one continuous target, even when it takes only a few actions.
// A longer milestone series keeps its exact fraction instead of truncating it.
constexpr PipProgress CardPips(bool task, int32_t reached, int32_t total, int64_t milestone_span = 0)
{
  if (total <= 0 || reached < 0 || reached > total)
    return {};
  if (task)
    return {1, reached == total ? 1 : 0, total};
  return total <= kMaxPips ? PipProgress{total, reached, milestone_span} : PipProgress{};
}

struct CardProgress {
  EventTrackerPips         pips  = EventTrackerPips::kEqual;
  EventTrackerTaskProgress daily = EventTrackerTaskProgress::kBar;
  EventTrackerTaskProgress at    = EventTrackerTaskProgress::kBar;

  bool operator==(const CardProgress&) const = default;

  // Older installations could select different modes for the two tasks. Keep those choices
  // until the player selects a shared mode, using the default bar for SLBs in the meantime.
  constexpr std::optional<EventTrackerTaskProgress> SharedMode() const
  {
    if (daily != at)
      return std::nullopt;
    return daily;
  }

  constexpr PipProgress For(const solo_leaderboard::Placement& place) const
  { return SharedMode() == EventTrackerTaskProgress::kCount ? PipProgress{} : LeaderboardBar(place); }

  constexpr PipProgress For(std::string_view type, int32_t reached, int32_t total, int64_t span) const
  {
    if ((type == "DAILY" && daily == EventTrackerTaskProgress::kCount)
        || (type == "AT" && at == EventTrackerTaskProgress::kCount))
      return {};
    const bool task = type == "DAILY" || type == "AT";
    if (!task && pips == EventTrackerPips::kFraction)
      return {};
    return CardPips(task, reached, total, span);
  }
};

constexpr Cell ArrangePip(Cell count, int32_t index, int32_t total)
{
  if (index < 0 || index >= total || total > kMaxPips)
    return {};
  const float pitch = (kPipWidth + kPipGap) / total;
  return {count.x + count.width - (total - index) * pitch + kPipGap, count.y + (count.height - 9) / 2, pitch - kPipGap,
          9};
}

// Reserve the gaps first. If a tier cannot show a partial fill with a visible remainder, use equal widths for the row.
constexpr double PipScale(PipProgress progress, const event_milestones::Spans& spans)
{
  if (progress.count < 2 || progress.count > kMaxPips || progress.earned < 0 || progress.earned > progress.count)
    return 0;
  if (progress.span != (progress.earned < progress.count ? spans[progress.earned] : 0))
    return 0;
  int64_t total = 0, smallest = INT64_MAX;
  for (int32_t i = 0; i < kMaxPips; ++i) {
    if (i >= progress.count) {
      if (spans[i])
        return 0;
      continue;
    }
    if (spans[i] <= 0 || spans[i] > INT64_MAX - total)
      return 0;
    total += spans[i];
    smallest = std::min(smallest, spans[i]);
  }
  const double width = kPipWidth - (progress.count - 1) * kPipGap;
  return width * smallest >= 3.0 * total ? width / total : 0;
}

constexpr std::array<Cell, kMaxPips> ArrangePips(Cell count, PipProgress progress, EventTrackerPips mode,
                                                 const event_milestones::Spans& spans)
{
  std::array<Cell, kMaxPips> cells{};
  const auto                 scale    = mode == EventTrackerPips::kProportional ? PipScale(progress, spans) : 0;
  int64_t                    previous = 0;
  for (int32_t i = 0; i < kMaxPips; ++i) {
    cells[i] = ArrangePip(count, i, progress.count);
    if (scale && i < progress.count) {
      cells[i].x     = count.x + count.width - kPipWidth + i * kPipGap + static_cast<float>(previous * scale);
      cells[i].width = static_cast<float>(spans[i] * scale);
      previous += spans[i];
    }
  }
  return cells;
}

// Completed segments are colored separately. Leave a visible gap until the next threshold is earned.
constexpr Cell PipFill(Cell pip, int64_t milestone_span, int64_t points_to_next)
{
  if (pip.width < 2 || points_to_next <= 0 || points_to_next >= milestone_span)
    return {};
  const double fraction = static_cast<double>(milestone_span - points_to_next) / milestone_span;
  const float  width    = static_cast<float>(pip.width * fraction);
  // Keep a first action visible even for large mining targets.
  pip.width = std::clamp(width, 1.f, pip.width - 1);
  return pip;
}

constexpr int32_t TabWidth(EventTrackerStrip strip)
{ return strip == EventTrackerStrip::kBand ? kPanelPixels : kCardTabWidth; }

constexpr Cell CardTab(Cell clock, EventTrackerStrip strip)
{ return clock.height ? Cell{0, clock.y, static_cast<float>(TabWidth(strip)), clock.height} : Cell{}; }

constexpr Cell PhDBandClock(Cell clock)
{ return clock.height ? Cell{0, clock.y, kPhDWidth, clock.height} : Cell{}; }

constexpr Cell PhDBandLabel(Cell clock)
{ return clock.height ? Cell{kPhDClockX, clock.y, clock.width, clock.height} : Cell{}; }

constexpr Cell CardRule(Cell clock, EventTrackerStrip strip = EventTrackerStrip::kLine)
{
  if (!clock.height)
    return {};
  if (strip == EventTrackerStrip::kBand) {
    const float start = clock.x + clock.width + kBandGap;
    return {start, clock.y, kWidth - kBandInset - start, clock.height};
  }
  const float x = clock.x + clock.width + 5;
  return {x, clock.y + (clock.height - 3) / 2, kWidth - x - 9, 3};
}

struct GroupTag {
  Cell edge, fill, text;
};

constexpr GroupTag ArrangeGroupTag(EventTrackerLabels labels, bool phd_cards = false)
{
  if (phd_cards) {
    constexpr Cell edge{kPhDInset, 0, 4, 25}, flag{kPhDInset + 4, 0, 58, 25};
    return {edge, flag, flag};
  }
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

constexpr Cell TypeRail(const Layout& cells, bool first, bool last, bool stripe = false,
                        EventTrackerSkin  skin  = EventTrackerSkin::kDefault,
                        EventTrackerStrip strip = EventTrackerStrip::kLine, bool next_tag = false,
                        std::string_view type = {})
{
  if (first && last && !stripe)
    return {};
  const bool  phd    = stripe && skin == EventTrackerSkin::kPhD;
  const bool  card   = phd && strip == EventTrackerStrip::kBand;
  const auto  edge   = ArrangeGroupTag(EventTrackerLabels::kStripe, card).edge;
  const float gap    = card ? kPhDGap : phd ? kBandGap : stripe ? 0 : 2;
  const float start  = first ? (stripe ? edge.y + edge.height : cells.type.y + cells.type.height) + gap : 0;
  const float bottom = cells.timer.height ? cells.timer.y : cells.height;
  const float end    = !last ? cells.height : card ? bottom - kPhDGap : bottom - 6;
  if (stripe) {
    // Count the next flag's top inset toward the gap between types sharing one card.
    if (phd && last && next_tag)
      return {edge.x, start, edge.width, cells.height + edge.y - gap - start};
    return {edge.x, start, edge.width, end - start};
  }
  // A Cards bar puts the player's rank below the SLB tag. Keep the entire group's
  // connector to its left, even when only some rows have a comparison.
  const float x = type == "SLB" ? cells.type.x : cells.type.x + (cells.type.width - 1) / 2;
  return {x, start, 1, end - start};
}

constexpr GroupLines ArrangeGroupLines(const Layout& cells, bool first, bool last, bool divider, bool stripe = false)
{
  const auto& clock = cells.timer;
  const float left  = first ? 10 : kGroupTitleX;
  GroupLines  lines{};
  if (divider)
    lines.divider = {left, 0, kWidth - 10 - left, 1};
  lines.rail = TypeRail(cells, first, last, stripe);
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
                         bool group_timer = true, float group_count = 44,
                         EventTrackerStrip strip = EventTrackerStrip::kLine, bool phd_cards = false)
{
  const float extra = wrap ? 20 : 0;
  // Size for the full fraction at completion, so scoring never moves the title or timer.
  const float wider = daily_target >= 1000000 ? 108 : daily_target >= 100 ? 56 : 0;
  const float tag   = daily_target > 0 ? 12 : 0;
  const float right = kWidth - (style == EventTrackerStyle::kDetailed ? 12 : 10);
  switch (style) {
    case EventTrackerStyle::kGrouped:
    case EventTrackerStyle::kCards: {
      // Use one column for the page. Even a pair of ten-digit counts must leave room for progress.
      const float count  = group_count > 0 ? (group_count < 164 ? group_count : 164) : 44;
      const float title  = phd_cards ? kPhDTitleX : kGroupTitleX;
      const float end    = phd_cards ? kPhDWidth - kPhDInset - 6 : right;
      const float points = title + count + kGroupGap;
      const float height = 46 + extra;
      const float tab    = strip == EventTrackerStrip::kBand ? kBandInset : 0;
      const Cell  clock  = !group_timer                         ? Cell{}
                           : style == EventTrackerStyle::kCards ? Cell{tab, height, kCardTabWidth, kCardClock}
                                                                : Cell{(kWidth - 90) / 2, height, 90, kGroupClock};
      return {ArrangeGroupTag(EventTrackerLabels::kText, phd_cards).text,
              {title, 2, end - title, 22 + extra},
              {title, 24 + extra, count, 20},
              {points, 24 + extra, end - points, 20},
              clock,
              height + (group_timer ? ClockSpace(style) : 0)};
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
    const size_t clocks = IsGrouped(style) ? (rows < timed_groups ? rows : timed_groups) : 0;
    if (rows * normal + clocks * ClockSpace(style) + 2 * kPadding + (rows < total ? kFooterHeight : 0) <= available)
      break;
    --rows;
  }
  return rows;
}
} // namespace event_tracker
