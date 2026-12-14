#pragma once

#include <Windows.h>
#include <array>
#include <cstddef>
#include <optional>
#include <unity/input.h>

namespace unity::input_detail
{
// The frame owns this cache. Windows can rule out a stale Unity hold, while Unity still classifies
// distinctions such as AltGr versus right Alt and Command versus the Windows key.
class WindowsHeldModifiers
{
public:
  template <typename Observe> bool Confirm(KeyCode key, bool held, Observe observe)
  {
    if (!held)
      return false;
    const auto slot = ModifierSlot(key);
    if (slot == Count)
      return true;
    auto& confirmed = confirmed_[slot];
    if (!confirmed)
      confirmed = observe(kVirtualKeys[slot]).value_or(true);
    return *confirmed;
  }

private:
  enum Slot : std::size_t { LeftShift, RightShift, LeftCtrl, RightCtrl, LeftAlt, RightAlt, LeftWin, RightWin, Count };

  static constexpr Slot ModifierSlot(KeyCode key)
  {
    switch (key) {
      case KeyCode::LeftShift:
        return LeftShift;
      case KeyCode::RightShift:
        return RightShift;
      case KeyCode::LeftControl:
        return LeftCtrl;
      case KeyCode::RightControl:
        return RightCtrl;
      case KeyCode::LeftAlt:
        return LeftAlt;
      case KeyCode::RightAlt:
      case KeyCode::AltGr:
        return RightAlt;
      case KeyCode::LeftWindows:
      case KeyCode::LeftCommand:
        return LeftWin;
      case KeyCode::RightWindows:
      case KeyCode::RightCommand:
        return RightWin;
      default:
        return Count;
    }
  }

  static constexpr std::array<int, Count> kVirtualKeys{VK_LSHIFT, VK_RSHIFT, VK_LCONTROL, VK_RCONTROL,
                                                       VK_LMENU,  VK_RMENU,  VK_LWIN,     VK_RWIN};
  std::array<std::optional<bool>, Count>  confirmed_{};
};
} // namespace unity::input_detail
