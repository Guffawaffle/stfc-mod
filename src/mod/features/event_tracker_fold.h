#pragma once

#include "features/event_tracker_background.h"

#include <chrono>
#include <format>
#include <string>

namespace event_tracker
{
// The reference origin is the header, seven units below the top edge of the arrow panel.
// Keep the tab's pivot on the arrow even for styles with a different body width.
constexpr Cell FoldCell(float width, float x, float y, float w, float h)
{ return {width + (x - 391) * kPhDScale, (y + 7) * kPhDScale, w * kPhDScale, h * kPhDScale}; }

constexpr Cell FoldHit(float width)
{ return FoldCell(width, 395, 20, 49, 74); }

constexpr Cell FoldTab(float width)
{ return FoldCell(width, 391, 7, 56, 88); }

inline constexpr Cell  kPhDNext  = PhDTab(7 * kPhDScale, 25 * kPhDScale);
inline constexpr float kPhDNextX = kPhDNext.x / kPhDScale; // Header art uses design units.

inline std::string HeaderText(const Page& page, size_t total)
{
  if (page.count == total)
    return std::format("{} event{}", total, total == 1 ? "" : "s");
  return std::format("{}–{} of {} events", page.first + 1, page.first + page.count, total);
}

// Evaluate the time coordinate first. The easing curve is cubic-bezier(.4, 0, .2, 1).
inline float FoldEase(float elapsed)
{
  if (elapsed <= 0 || elapsed >= 1)
    return std::clamp(elapsed, 0.f, 1.f);
  float lo = 0, hi = 1;
  for (int i = 0; i < 14; ++i) {
    const float t           = (lo + hi) / 2;
    const float x           = t * (1.2f + t * (-1.8f + 1.6f * t));
    (x < elapsed ? lo : hi) = t;
  }
  const float t = (lo + hi) / 2;
  return t * t * (3 - 2 * t);
}

struct FoldState {
  using Clock                     = std::chrono::steady_clock;
  static constexpr auto duration  = std::chrono::milliseconds(300);
  bool                  collapsed = false;
  Clock::time_point     until{};

  bool Moving(Clock::time_point now) const
  { return now < until; }

  void Toggle(Clock::time_point now)
  {
    collapsed = !collapsed;
    until     = now + duration;
  }

  float Amount(Clock::time_point now) const
  {
    if (!Moving(now))
      return collapsed ? 1.f : 0.f;
    const auto left = std::chrono::duration<float, std::milli>(until - now).count() / duration.count();
    return FoldEase(collapsed ? 1 - left : left);
  }
};

struct FoldFrame {
  Cell  clip;
  float panel_alpha, tab_alpha, tab_scale;
};

// Only the clip changes. Rows keep their full width, scale and line breaks during the fold.
inline FoldFrame ArrangeFold(float amount, float width, float height, float extra_left)
{
  const auto  tab    = FoldTab(width);
  const float left   = std::lerp(-extra_left, tab.x, amount);
  const float top    = tab.y * amount;
  const float bottom = std::lerp(std::max(height, kFoldHeight), tab.y + tab.height, amount);
  const float fade   = std::clamp((amount - .45f) / .55f, 0.f, 1.f);
  return {
      {left, top, tab.x + tab.width - left, bottom - top}, std::min(1.f, (1 - amount) / .3f), fade, .8f + .2f * fade};
}

// Draw the fixed pieces once at double resolution. All text and the separate hit targets stay native.
enum class FoldArt { Panel, Tab, Header, HeaderNext, Chevron, ThinEdge, ThinLabel, FilledLabel, FilledLine };

struct ArtSize {
  int width, height;
};

constexpr ArtSize FoldSize(FoldArt piece)
{
  switch (piece) {
    case FoldArt::Panel:
      return {219, 108};
    case FoldArt::Tab:
      return {56, 97}; // includes the nine units of badge overhang
    case FoldArt::Chevron:
      return {10, 14};
    case FoldArt::ThinEdge:
      return {4, 25};
    case FoldArt::ThinLabel:
      return {58, 25};
    case FoldArt::FilledLabel:
      return {62, 25};
    case FoldArt::FilledLine:
      return {329, 10};
    default:
      return {408, 45};
  }
}

inline void FoldPanelPixel(uint8_t* pixel, float x, float y, const PhDPalette& colors)
{
  constexpr PhDStop vertical[]   = {{0, 1},       {.11f, 1},    {.19f, .94f}, {.33f, .82f}, {.48f, .72f}, {.63f, .60f},
                                    {.70f, .50f}, {.78f, .33f}, {.85f, .16f}, {.93f, .06f}, {1, 0}};
  constexpr PhDStop horizontal[] = {{0, 0},       {.18f, 0},    {.24f, .13f}, {.35f, .39f}, {.46f, .59f},
                                    {.57f, .74f}, {.79f, .91f}, {.9f, 1},     {1, 1}};
  constexpr PhDStop top[]        = {{0, 0}, {.13f, .60f}, {.57f, .75f}, {.95f, 1}, {1, 1}};
  constexpr PhDStop right[]      = {{0, .85f}, {.42f, .67f}, {.7f, .5f}, {.88f, .17f}, {1, 0}};
  const float       u = x / 219, v = y / 108;
  const float       edge = 4 - std::hypot(std::max(0.f, x - 215), std::max(0.f, 4 - y));
  if (edge < 0)
    return;
  if (edge < 1.2f) {
    PhDPixel(pixel, colors.edge, colors.edge, 0, y < 2 ? PhDFade(u, top) : PhDFade(v, right));
    return;
  }
  const float distance = std::abs(y - 58);
  if (distance <= 15 && x >= 185 + 4 * (1 - distance / 15) && x <= 203 - 18 * distance / 15) {
    PhDPixel(pixel, 0xdee7e8, 0xdee7e8, 0);
    return;
  }
  PhDPixel(pixel, colors.panel, colors.panel, 0, .82f * PhDFade(u, horizontal) * PhDFade(v, vertical));
}

inline void FoldTabPixel(uint8_t* pixel, float x, float y, const PhDPalette& colors)
{
  const float badge = std::hypot(std::max(0.f, std::abs(x - 30) - 12), std::max(0.f, std::abs(y - 16) - 12));
  if (badge <= 4) {
    PhDPixel(pixel, 0xb0282e, 0xff3b3b, badge >= 2 ? 1.f : 0.f);
    return;
  }
  y -= 9;
  const float v      = std::abs(y - 44);
  const float corner = 4 - std::hypot(std::max(0.f, x - 51), std::max(0.f, v - 39));
  const float edge   = std::min({corner, x - 1, (10 * x + 14 * (43 - v) - 150) / std::sqrt(296.f)});
  if (edge < -.75f)
    return;
  if (edge < .75f) {
    PhDPixel(pixel, colors.edge, colors.edge, 0);
    return;
  }
  if (((x >= 12 && x < 18) || (x >= 22 && x < 45)) && std::abs(y - 47) < 13
      && std::abs(std::remainder(y - 47, 10.f)) < 2.5f) {
    PhDPixel(pixel, 0xeef3ef, 0xeef3ef, 0);
    return;
  }
  const float r = std::min(1.f, std::hypot(x / 56 - .42f, y / 88 - .38f) / .75f);
  if (r < .5f)
    PhDPixel(pixel, colors.timer, colors.bar, 2 * r);
  else
    PhDPixel(pixel, colors.bar, colors.tab_edge, 2 * r - 1);
}

inline void FoldHeaderPixel(uint8_t* pixel, float x, float y, const PhDPalette& colors, bool paged, bool classic)
{
  const float outer = classic ? 25.f : 8.f;
  const float inner = classic ? 10.f : 8.f;
  const float cx = 62 + inner, cy = 25 + inner;
  if (x >= 395 && std::hypot(x - 395, y - 12.5f) <= 12.5f)
    PhDPixel(pixel, colors.accent, colors.accent, 0);
  if (x >= 391 || (x < outer && y < outer && std::hypot(outer - x, outer - y) > outer))
    return;
  if (paged && x >= kPhDNextX && y < 25)
    PhDPixel(pixel, colors.timer, colors.timer, 0);
  else if ((y < 25 && (!paged || x < kPhDNextX - 4)) || (x < 62 && y < 41)
           || (x < cx && y < cy && std::hypot(cx - x, cy - y) >= inner))
    PhDPixel(pixel, colors.bar, colors.bar, 0);
  else
    PhDPixel(pixel, colors.background.back(), colors.background.back(), 0, .66f);
}

inline std::vector<uint8_t> FoldPixels(FoldArt piece, EventTrackerSkin skin, bool classic_header = false)
{
  const auto           colors = PhDColors(skin);
  const auto           size   = FoldSize(piece);
  std::vector<uint8_t> pixels(size.width * size.height * 16);
  for (int j = 0; j < size.height * 2; ++j) {
    for (int i = 0; i < size.width * 2; ++i) {
      auto*       pixel = pixels.data() + 4 * (j * size.width * 2 + i);
      const float x = (i + .5f) / 2, y = size.height - (j + .5f) / 2;
      switch (piece) {
        case FoldArt::Panel:
          FoldPanelPixel(pixel, x, y, colors);
          break;
        case FoldArt::Tab:
          FoldTabPixel(pixel, x, y, colors);
          break;
        case FoldArt::ThinEdge:
        case FoldArt::ThinLabel:
        case FoldArt::FilledLabel: {
          // White masks take their tint from the event type. Both thin pieces share one curve.
          const float u = x + (piece == FoldArt::ThinLabel ? 4 : 0);
          if (u >= 8 || y >= 8 || std::hypot(8 - u, 8 - y) <= 8)
            PhDPixel(pixel, 0xffffff, 0xffffff, 0);
          break;
        }
        case FoldArt::FilledLine:
          if (y < 2 || (x < 8 && std::hypot(8 - x, 10 - y) >= 8))
            PhDPixel(pixel, 0xffffff, 0xffffff, 0);
          break;
        case FoldArt::Chevron:
          if (std::abs(x + std::abs(y - 7) - 7.5f) < 2.1f)
            PhDPixel(pixel, 0x050b06, 0x050b06, 0);
          break;
        default:
          FoldHeaderPixel(pixel, x, y, colors, piece == FoldArt::HeaderNext, classic_header);
          break;
      }
    }
  }
  return pixels;
}
} // namespace event_tracker
