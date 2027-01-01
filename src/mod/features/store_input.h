#pragma once
#include "text.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>

namespace store_input
{
constexpr bool CanPrompt(bool frame_ready, bool editor_installed, bool editor_available)
{ return frame_ready && (!editor_installed || editor_available); }

// A temporary loss of the title bar suspends filtering without ending the visit.
struct SearchDraft {
  std::string text;
  bool        visible{};

  std::string_view Query() const
  { return visible ? StripAsciiWhitespace(text) : std::string_view{}; }

  bool Update(bool reset, bool shown, std::string value)
  {
    const bool changed = Query() != (shown && !reset ? StripAsciiWhitespace(value) : std::string_view{});
    visible            = shown;
    if (reset)
      text.clear();
    else if (shown)
      text = std::move(value);
    return changed;
  }
};

// Measure through opening animations, then check occasionally for native
// layout changes such as resizing, text updates or a new canvas scale.
struct SearchLayout {
  using Clock = std::chrono::steady_clock;
  Clock::time_point                   next{};
  std::optional<std::array<float, 4>> previous;
  unsigned                            stable{};
  bool                                visible{};

  bool Changed(float width, float height, float x, float y)
  {
    const std::array<float, 4> value{width, height, x, y};
    if (previous == value)
      return false;
    previous = value;
    stable   = 0;
    return true;
  }

  bool Update(Clock::time_point now, bool reset, auto measure)
  {
    using namespace std::chrono_literals;
    if (reset)
      *this = {};
    if (now < next)
      return visible;
    visible = measure();
    if (!visible) {
      previous.reset();
      stable = 0;
      next   = now + 100ms;
    } else if (stable < 3)
      ++stable;
    else
      next = now + 250ms;
    return visible;
  }
};

struct SearchSize {
  float width, height;
};
inline std::optional<SearchSize> TitleSearch(float title_width, float info_left, float info_height)
{
  if (!std::isfinite(title_width) || !std::isfinite(info_left) || !std::isfinite(info_height) || info_height <= 0
      || info_left > title_width)
    return {};
  const float h     = std::clamp(info_height, 36.f, 56.f);
  const float width = std::min({h * 6.6f, 360.f, info_left - h * .5f - title_width * .44f});
  if (width < 125.f)
    return {};
  return SearchSize{width, h};
}

// The two stores put their native bulk controls at opposite ends of the
// screen. Keep the list in the title strip, clear of the resource counters.
struct ClaimLayout {
  static constexpr float panel_width = 674, header = 50, card = 148, footer = 48;
  float                  button_width, center, left, top;
  size_t                 rows;
  // Both transforms use centered anchors, so opening chat usually needs no redraw.
  ClaimLayout Relative(float canvas) const
  { return {button_width, center - canvas / 2, left - canvas / 2, top, rows}; }
  bool operator==(const ClaimLayout&) const = default;
};
inline std::optional<ClaimLayout> ClaimList(float width, float height)
{
  using L = ClaimLayout;
  // Keep the opener and panel together to the left of the centered banner
  // when the full panel fits between it and the category rail.
  constexpr float banner_half = 390, rail = 280;
  const bool      beside = width / 2 >= rail + L::panel_width + banner_half;
  const float     top    = beside ? 78.f : height >= 520 ? 174.f : 72.f;
  const float space = height - top - L::header - L::footer - 8;
  if (!std::isfinite(width) || !std::isfinite(height) || width < L::panel_width + 16 || space < L::card)
    return {};
  const float button = width >= 1360 ? 224.f : 140.f;
  const float center = beside ? width / 2 - banner_half - L::panel_width / 2
                              : std::clamp(width - 684 - button / 2, 112 + button / 2, width / 2);
  const float left   = std::clamp(center - L::panel_width / 2, 8.f, width - L::panel_width - 8);
  return L{button, center, left, top, size_t(std::clamp(space / L::card, 1.f, 4.f))};
}

// Coordinates are local to the store canvas, measured from its upper left.
// Prefer the space immediately above the card, then the side facing inward.
// A clipped card with its chip offscreen cannot own a decision.
struct OfferBounds {
  float left, top, right, bottom;
  bool  operator==(const OfferBounds&) const = default;
  struct Position {
    float x, y;
  };
  Position Chip() const
  { return {(left + right) / 2, top + (bottom - top) * .46f}; }
  bool ChipInside(const OfferBounds& clip) const
  {
    const auto [x, y] = Chip();
    return left < right && top < bottom && std::isfinite(clip.left) && std::isfinite(clip.right)
           && std::isfinite(clip.top) && std::isfinite(clip.bottom) && clip.left < clip.right && clip.top < clip.bottom
           && x >= clip.left && x <= clip.right && y >= clip.top && y <= clip.bottom;
  }
  std::optional<Position> Place(float width, float height, float w, float h) const
  {
    constexpr float gap = 8;
    if (!ChipInside({0, 0, width, height}) || width < w + gap * 2 || height < h + gap * 2)
      return {};
    const auto [x, y]    = Chip();
    const float centered = std::clamp(x - w / 2, gap, width - w - gap);
    const float beside   = std::clamp(y - h / 2, gap, height - h - gap);
    if (top >= h + gap * 2)
      return Position{centered, top - gap - h};
    if (right + w + gap * 2 <= width)
      return Position{right + gap, beside};
    if (left >= w + gap * 2)
      return Position{left - gap - w, beside};
    if (bottom + h + gap * 2 <= height)
      return Position{centered, bottom + gap};
    // On a small canvas keep the native action at the foot of the tile clear.
    return Position{centered, std::clamp(y - gap - h, gap, height - h - gap)};
  }
};

// A toggle or automatic update can change the list before shortcut dispatch.
struct DrawerInput {
  std::optional<int> blocked_frame;
  void BeforeChange(bool open, bool clicked, auto frame)
  {
    if (open || clicked)
      blocked_frame = frame();
  }
  bool               Owns(bool open, auto frame)
  {
    if (open)
      return true;
    if (!blocked_frame)
      return false;
    if (*blocked_frame == frame())
      return true;
    blocked_frame.reset();
    return false;
  }
};

enum class Key { None, Up, Down, Claim };

constexpr Key Press(bool up, bool down, bool claim, bool blocked)
{
  if (blocked || int(up) + int(down) + int(claim) != 1)
    return Key::None;
  return up ? Key::Up : down ? Key::Down : Key::Claim;
}
constexpr int Adjacent(int selected, int count, int direction, auto available)
{
  if (selected < 0 || selected >= count || (direction != 1 && direction != -1))
    return -1;
  for (int i = selected + direction; i >= 0 && i < count; i += direction)
    if (available(i))
      return i;
  return -1;
}
template <class Move, class Claim> bool Dispatch(Key key, bool enabled, Move move, Claim claim)
{
  if (key == Key::Claim)
    return enabled && claim();
  if (key == Key::Up || key == Key::Down)
    return move(key == Key::Up ? -1 : 1);
  return false;
}
enum class Escape { Native, Selection, Exit };
constexpr Escape RouteEscape(bool covered, bool placement, bool selected)
{
  if (covered || placement)
    return Escape::Native;
  return selected ? Escape::Selection : Escape::Exit;
}

class Decision
{
  bool pending_ = true;

public:
  bool Commit(bool accept, bool unchanged, auto send)
  {
    if (!pending_)
      return false;
    pending_ = false;
    if (!accept || !unchanged)
      return false;
    send();
    return true;
  }
};
} // namespace store_input
