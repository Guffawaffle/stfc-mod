#pragma once
#include <algorithm>
#include <cmath>
#include <optional>

namespace store_input
{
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
