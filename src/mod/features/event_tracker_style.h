#pragma once

#include "event_leaderboard.h"
#include "event_milestones.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

enum class EventTrackerStyle { kCompact, kDetailed, kSlim, kGrouped, kCards, kPhD, kPhDClassic };
enum class EventTrackerSkin { kDefault, kMjHat, kGreen, kPicard };
enum class EventTrackerLabels { kText, kBadge, kStripe };
enum class EventTrackerNext { kBottom, kTop };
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
inline constexpr int32_t kTimerFontSize = 16, kGreenClockX = static_cast<int32_t>(kWidth) - kBandInset - kCardTabWidth;
inline constexpr int32_t kGreenBandInset = (static_cast<int32_t>(kCardClock) - kTimerFontSize) / 2;

// Anchor the body to the drawer's three tiles. Only the gap and cap extend into the arrow gutter.
inline constexpr int     kPhDBody = 336, kPhDGlow = 84;
inline constexpr int     kPhDWidth = 404, kPhDElbow = 34, kPhDRunStart = 28;
inline constexpr int     kPhDFilledRunStart = 76;
inline constexpr int64_t kPhDDay      = 24 * 60 * 60;
inline constexpr float   kPhDScale    = kPhDBody / 391.f;
inline constexpr float   kPhDOverhang = 13 * kPhDScale, kPhDGap = 9 * kPhDScale;
inline constexpr float   kPhDClock = 18 * kPhDScale, kPhDRow = 54 * kPhDScale;
// The arrow panel begins seven design units above the header. The first flag starts 45 below it.
inline constexpr float kPhDHeaderSpace = 52 * kPhDScale - kPadding;
inline constexpr float kFoldWidth = 56 * kPhDScale, kFoldHeight = 108 * kPhDScale;

constexpr bool IsPhD(EventTrackerStyle style)
{ return style == EventTrackerStyle::kPhD || style == EventTrackerStyle::kPhDClassic; }

constexpr EventTrackerNext NextPosition(EventTrackerStyle style, EventTrackerNext preference)
{ return IsPhD(style) ? EventTrackerNext::kTop : preference; }

constexpr bool IsCardStyle(EventTrackerStyle style)
{ return style == EventTrackerStyle::kCards || IsPhD(style); }

constexpr float CrestSize(EventTrackerStyle style)
{ return style == EventTrackerStyle::kDetailed ? 100.f : style == EventTrackerStyle::kSlim ? 62.f : 80.f; }

constexpr bool HasCrest(EventTrackerSkin skin, bool artwork)
{ return skin == EventTrackerSkin::kMjHat && artwork; }

inline constexpr int32_t kPanelPixels = static_cast<int32_t>(kWidth), kPanelSampleHeight = 2 * kCardCap + 2;
inline constexpr int32_t kMaxPips = event_milestones::Spans{}.size();

constexpr bool IsGrouped(EventTrackerStyle style)
{ return style == EventTrackerStyle::kGrouped || IsCardStyle(style); }

// Only change the rendered values. The player keeps their choices for the other styles.
constexpr void ApplyCardDesign(EventTrackerStyle style, EventTrackerLabels& labels, EventTrackerStrip& strip,
                               bool& rounded)
{
  if (IsPhD(style)) {
    labels  = EventTrackerLabels::kStripe;
    strip   = EventTrackerStrip::kBand;
    rounded = false;
  }
}

struct PhDFlag {
  uint32_t bright, deep, tint, solid;
};

constexpr PhDFlag FlagColors(std::string_view type, EventTrackerStyle style = EventTrackerStyle::kPhD)
{
  if (type == "SMS")
    return {0x52defb, 0x2fa0d2, 0x38bdf8, 0x1c5c74};
  if (type == "DAILY")
    return {0x9ae3ac, 0x579869, 0x36ca67, 0x31583e};
  if (type == "AMS" || type == "ALB" || type == "XALB")
    return {0xcbb8ff, 0x8467d0, 0xa78bfa, 0x483f73};
  if (event_leaderboard::IsBoard(type))
    return {0x7debd9, style == EventTrackerStyle::kPhDClassic ? 0x2bbca7u : 0x259c8cu, 0x2dd4bf, 0x175a50};
  if (type == "AT")
    return {0xb4d8c0, 0x5f8a6d, 0x7fb391, 0x355140};
  if (type == "TICKET")
    return {0x9fcbff, 0x4680cf, 0x60a5fa, 0x284c73};
  return {0xd9deda, 0x6c7775, 0xc5d1c8, 0x3c4744};
}

constexpr float ClockSpace(EventTrackerStyle style)
{
  if (!IsCardStyle(style))
    return kGroupClock;
  return IsPhD(style) ? 26 * kPhDScale + kPhDGap : kCardClock + kCardGap;
}

// All coordinates are local to one row. Keep the timer independent of title measurement.
struct Cell {
  float x, y, width, height;
};

struct Layout {
  Cell  type, title, count, points, timer;
  float height;
};

// Use three of the row's five trailing units below the filled card's top rule.
// The rail, timer and following row stay anchored.
constexpr void InsetFilledHeading(Layout& row, Cell& label)
{
  constexpr float inset = 3 * kPhDScale;
  label.y += inset;
  row.title.y += inset;
  row.count.y += inset;
  row.points.y += inset;
}

struct PipProgress {
  int32_t count, earned;
  int64_t span;
};

// A comparison uses the same single track as a task. A tie fills the track without changing the place.
constexpr PipProgress LeaderboardBar(const event_leaderboard::Placement& place)
{
  if (!place.score || !place.gap || *place.gap < 0 || *place.score < 0 || *place.gap > INT64_MAX - *place.score)
    return {};
  return {1, *place.gap == 0 ? 1 : 0, *place.score + *place.gap};
}

// A bar occupies the count column. Keep the exact position just under the type tag on that row.
constexpr Cell LeaderboardRank(Cell count, EventTrackerStyle style = EventTrackerStyle::kCards, bool filled = false)
{
  if (IsPhD(style))
    return {(filled ? 3 : 5) * kPhDScale, std::max(count.y, 25 * kPhDScale), 56 * kPhDScale, count.height - 2};
  return {15, count.y + 2, kGroupTitleX - 20, count.height - 2};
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

  // Keep older per-task and milestone-only choices until the player selects a mode for all events.
  // A shared Count overrides the saved segment width without erasing it.
  constexpr std::optional<EventTrackerTaskProgress> SharedMode() const
  {
    if (daily != at || (daily == EventTrackerTaskProgress::kBar && pips == EventTrackerPips::kFraction))
      return std::nullopt;
    return daily;
  }

  constexpr PipProgress For(const event_leaderboard::Placement& place) const
  { return SharedMode() == EventTrackerTaskProgress::kCount ? PipProgress{} : LeaderboardBar(place); }

  constexpr PipProgress For(std::string_view type, int32_t reached, int32_t total, int64_t span) const
  {
    if ((type == "DAILY" && daily == EventTrackerTaskProgress::kCount)
        || (type == "AT" && at == EventTrackerTaskProgress::kCount))
      return {};
    const bool task = type == "DAILY" || type == "AT";
    if (!task && (pips == EventTrackerPips::kFraction || SharedMode() == EventTrackerTaskProgress::kCount))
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

constexpr Cell GreenBandClock(Cell clock)
{ return clock.height ? Cell{kGreenClockX, clock.y + kGreenBandInset, kCardTabWidth, kTimerFontSize} : Cell{}; }

// Keep the full line height for auto-sizing. TMP centers the glyphs on the band's midline.
constexpr Cell GreenBandLabel(Cell clock)
{ return clock.height ? Cell{kGreenClockX, clock.y, clock.width, clock.height} : Cell{}; }

// Next and the countdowns share one right-aligned column in HUD units.
constexpr Cell PhDTab(float y, float height)
{ return {kPhDBody - kCardTabWidth, y, kCardTabWidth, height}; }

struct PhDBand {
  Cell frame, remaining, marker, used, time;
};

// All events sharing a deadline use the same final day, even if they started at different times.
// Keep the elbow fixed. Only the straight run between it and the clock drains.
constexpr PhDBand ArrangePhDBand(Cell clock, int64_t seconds, bool filled = false)
{
  if (!clock.height || seconds <= 0)
    return {};
  const float     start = (filled ? kPhDFilledRunStart : kPhDRunStart) * kPhDScale;
  const float     span  = clock.x - 4 * kPhDScale - start;
  const float     mark  = seconds >= kPhDDay ? 0.f : span * .025f;
  const float     left  = (span - mark) * (float(std::min(seconds, kPhDDay)) / kPhDDay);
  return {{0, clock.y - 16 * kPhDScale, kPhDBody + kPhDOverhang, kPhDElbow * kPhDScale},
          {start, clock.y, left, kPhDClock},
          {start + left, clock.y, mark, kPhDClock},
          {start + left + mark, clock.y, span - mark - left, kPhDClock},
          clock};
}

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

constexpr GroupTag ArrangeGroupTag(EventTrackerLabels labels, EventTrackerStyle style = EventTrackerStyle::kCards,
                                   bool filled = false)
{
  if (IsPhD(style)) {
    if (filled) {
      // The solid heading owns the full label column. Its second image draws only the top of a new card.
      constexpr Cell block{0, 0, 62 * kPhDScale, 25 * kPhDScale};
      return {block, {block.width, 0, kPhDBody - block.width, 10 * kPhDScale}, block};
    }
    constexpr Cell edge{0, 0, 4 * kPhDScale, 25 * kPhDScale}, flag{edge.width, 0, 58 * kPhDScale, edge.height};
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
                        std::string_view type = {}, EventTrackerStyle style = EventTrackerStyle::kCards,
                        bool filled = false)
{
  if (first && last && !stripe)
    return {};
  if (stripe && IsPhD(style)) {
    const auto  edge   = ArrangeGroupTag(EventTrackerLabels::kStripe, style, filled).edge;
    const float gap    = 4 * kPhDScale;
    const float start  = first ? edge.height + (filled ? 0 : gap) : 0;
    const float bottom = cells.timer.height ? cells.timer.y - (filled ? 8 : 16) * kPhDScale : cells.height;
    return {edge.x, start, edge.width, (last ? bottom - gap : cells.height) - start};
  }
  const bool  green_stripe = stripe && skin == EventTrackerSkin::kGreen;
  const float gap          = !stripe ? 2 : green_stripe ? kBandGap : 0;
  const float start        = first ? cells.type.y + cells.type.height + gap : 0;
  const float bottom       = cells.timer.height ? cells.timer.y : cells.height;
  // Measure to the first painted pixel, not the top of the padded texture.
  const bool  band = green_stripe && strip == EventTrackerStrip::kBand && cells.timer.height;
  const float end  = last ? bottom - (band ? kBandGap - kGreenBandInset : 6) : cells.height;
  if (stripe) {
    constexpr auto edge = ArrangeGroupTag(EventTrackerLabels::kStripe).edge;
    // Inside a card the next tag already has a top inset. Count it toward the gap.
    if (green_stripe && last && next_tag)
      return {edge.x, start, edge.width, cells.height + edge.y - kBandGap - start};
    return {edge.x, start, edge.width, end - start};
  }
  // A Cards bar puts the rank below the leaderboard tag. Keep the entire group's
  // connector to its left, even when only some rows have a comparison.
  const float x = event_leaderboard::IsBoard(type) ? cells.type.x : cells.type.x + (cells.type.width - 1) / 2;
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
                         EventTrackerStrip strip = EventTrackerStrip::kLine)
{
  const float extra = wrap ? 20 : 0;
  // Size for the full fraction at completion, so scoring never moves the title or timer.
  const float wider = daily_target >= 1000000 ? 108 : daily_target >= 100 ? 56 : 0;
  const float tag   = daily_target > 0 ? 12 : 0;
  const float right = kWidth - (style == EventTrackerStyle::kDetailed ? 12 : 10);
  switch (style) {
    case EventTrackerStyle::kGrouped:
    case EventTrackerStyle::kCards:
    case EventTrackerStyle::kPhD:
    case EventTrackerStyle::kPhDClassic: {
      // Use one column for the page. Even a pair of ten-digit counts must leave room for progress.
      const float count = group_count > 0 ? (group_count < 164 ? group_count : 164) : 44;
      if (IsPhD(style)) {
        const float title = 69 * kPhDScale, end = kPhDBody - 6 * kPhDScale;
        const float points = title + count + 13 * kPhDScale;
        const float lines  = (wrap ? 48 : 24) * kPhDScale;
        const float height = kPhDRow + (wrap ? 24 * kPhDScale : 0);
        // Keep the time column aligned across cards as the countdown loses digits or changes units.
        const Cell clock = group_timer ? PhDTab(height + 8 * kPhDScale, kPhDClock) : Cell{};
        return {ArrangeGroupTag(EventTrackerLabels::kStripe, style).text,
                {title, 0, end - title, lines},
                {title, lines, count, 25 * kPhDScale},
                {points, lines, end - points, 25 * kPhDScale},
                clock,
                height + (group_timer ? ClockSpace(style) : 0)};
      }
      const float points = kGroupTitleX + count + kGroupGap;
      const float height = 46 + extra;
      const float tab    = strip == EventTrackerStrip::kBand ? kBandInset : 0;
      const Cell  clock  = !group_timer                         ? Cell{}
                           : style == EventTrackerStyle::kCards ? Cell{tab, height, kCardTabWidth, kCardClock}
                                                                : Cell{(kWidth - 90) / 2, height, 90, kGroupClock};
      return {ArrangeGroupTag(EventTrackerLabels::kText).text,
              {kGroupTitleX, 2, right - kGroupTitleX, 22 + extra},
              {kGroupTitleX, 24 + extra, count, 20},
              {points, 24 + extra, right - points, 20},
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

// A page boundary can split a deadline. Each visible part needs its own clock.
// Keep only row indices across drawer rebuilds, never an event or a UI handle.
struct Page {
  size_t first = 0, count = 0, capacity = 0;
  // Keep the row selected with Next even when a temporary height moves the page boundary.
  size_t selected = 0;
  // Tallest page before optional title wrapping, including its own timers and pager.
  float tallest = 0;

  constexpr size_t Next(size_t total) const
  { return first + count < total ? first + count : 0; }
};

// Keep the largest page already built. A card-style footer needs a backdrop of its own.
struct RowPool {
  size_t lines, panels;
  bool   paged;
};

constexpr RowPool PlanPool(EventTrackerStyle style, size_t allocated, size_t total, size_t capacity)
{
  const bool paged = total > capacity;
  const auto lines = std::max(allocated, capacity);
  return {lines, IsCardStyle(style) ? lines + (!IsPhD(style) && paged) : 1, paged};
}

// Across this interval every title makes the same wrapping decision. A rejected
// title can fit before the next page boundary, even when the row count is unchanged.
struct WrapBudget {
  float minimum = 0, next = std::numeric_limits<float>::infinity();

  constexpr bool Take(float required, float available)
  {
    if (required <= available) {
      minimum = std::max(minimum, required);
      return true;
    }
    next = std::min(next, required);
    return false;
  }

  constexpr bool Fits(float available) const
  { return minimum <= available && available < next; }
};

struct PagingSpace {
  float before, after;
};

constexpr PagingSpace Paging(EventTrackerStyle style, bool paged, EventTrackerNext position)
{
  if (IsPhD(style))
    return {kPhDHeaderSpace, 0};
  if (!paged)
    return {};
  return position == EventTrackerNext::kTop ? PagingSpace{kFooterHeight, 0} : PagingSpace{0, kFooterHeight};
}

// Zero means Auto. A manual count is an upper bound, even on a short screen.
// Fit without a pager first; once needed, it stays available on the last page too.
constexpr Page FitPage(EventTrackerStyle style, size_t limit, size_t total, float available, size_t selected,
                       auto deadline)
{
  if (!total || !(available > 0))
    return {};
  const float normal = Arrange(style, false, false, 0, false).height;
  const auto  fit    = [&](size_t first, bool paged) {
    const float footer = Paging(style, paged, EventTrackerNext::kTop).before;
    size_t  count = 0, timers = 0;
    float   height   = 0;
    int64_t previous = 0;
    while (first + count < total && (!limit || count < limit)) {
      const auto end = IsGrouped(style) ? deadline(first + count) : 0;
      if (end > 0 && end != previous)
        ++timers;
      const float required = 2 * kPadding + footer + (count + 1) * normal + timers * ClockSpace(style);
      if (required > available)
        break;
      height   = required;
      previous = end;
      ++count;
    }
    return std::pair{count, height};
  };
  selected = std::min(selected, total - 1);
  if (!limit || total <= limit) {
    const auto [count, height] = fit(0, false);
    if (count == total)
      return {0, total, total, selected, height};
  }

  // Pool enough UI lines for the fullest page so Next never needs to recreate the panel.
  Page page{.selected = selected};
  for (size_t first = 0; first < total;) {
    const auto [count, height] = fit(first, true);
    if (!count)
      return {}; // Never put a partial row or a click target over Fleet Commander.
    if (selected >= first && selected < first + count) {
      page.first = first;
      page.count = count;
    }
    page.capacity = std::max(page.capacity, count);
    page.tallest  = std::max(page.tallest, height);
    first += count;
  }
  return page;
}

// All three edges are in drawer-local units. Missing buttons (e.g. during a
// scene change) keep a conservative share of the canvas clear below the tracker.
constexpr float AvailableHeight(float canvas_height, float offset, std::optional<float> commander)
{
  constexpr float clearance = 12;
  if (commander)
    return std::max(0.f, offset - *commander - clearance);
  return std::max(0.f, canvas_height * .48f + offset + 40);
}

// A target card hides the two controls used for sizing. Never spend that temporary space on more rows.
struct HudBounds {
  float top, available;
  bool  measured;
};

struct HudViewport {
  int32_t section, width, height;
  float   local_width, local_height;

  bool operator==(const HudViewport&) const = default;
};

struct TrackerPin {
  HudViewport              viewport{};
  float                    right = 0, bottom = 0, scale = 0;
  std::optional<HudBounds> bounds;

  // The expanded drawer ends 14 HUD units inside the screen. A returning menu can
  // catch it mid-slide. Keep that gutter for the tab, or a larger native inset.
  static constexpr float DrawerRight(float observed, float scale)
  { return std::min(observed, -14.f * scale); }

  static constexpr float TopOffset(float panelBottom = 0)
  { return std::min(-40.f, panelBottom - 8.f); }

  constexpr float Top(float offset) const
  { return bottom + offset * scale; }

  // Card artwork starts inside the root. Match that edge without following
  // page controls or moving the timers as the tracker folds.
  constexpr float BuffTop(float offset, EventTrackerStyle style) const
  { return Top(offset - (IsCardStyle(style) ? kPadding : 0.f)); }

  // Reserve the expanded artwork even while folded so targeting and folding never shift the timers.
  constexpr float BuffRight(float crest = 0) const
  { return right - (kDrawerInset + kWidth + crest + 22) * scale; }

  constexpr bool Matches(const HudViewport& current) const
  { return scale > 0 && viewport == current; }

  constexpr std::optional<HudBounds> ForTarget(const HudViewport& current, bool keep) const
  { return keep && Matches(current) ? bounds : std::nullopt; }
};
} // namespace event_tracker
