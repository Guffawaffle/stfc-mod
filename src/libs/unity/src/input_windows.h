#pragma once

#include <Windows.h>
#include <array>
#include <cstddef>
#include <optional>
#include <unity/input.h>

namespace unity::input_detail
{
// Windows can rule out a stale Unity hold, while Unity still classifies distinctions such as AltGr versus
// right Alt and Command versus the Windows key.
class WindowsHeldModifiers
{
public:
  void BeginFrame(bool consecutive)
  {
    for (std::size_t slot = 0; slot < Count; ++slot)
      released_before_[slot] = consecutive && observed_[slot] == false;
    observed_ = {};
  }

  template <typename Observe, typename Down> bool Confirm(KeyCode key, bool held, Observe observe, Down down)
  {
    if (!held)
      return false;
    const auto slot = ModifierSlot(key);
    if (slot == Count)
      return true;
    auto& observed = observed_[slot];
    if (!observed)
      observed = observe(kVirtualKeys[slot]).value_or(true);
    // A physical release can follow a valid Unity chord in the same frame. Let the first disagreement
    // preserve that chord. A new Unity key-down also supersedes the previous release sample.
    if (*observed || !released_before_[slot])
      return true;
    if (!down(key))
      return false;
    observed = true;
    return true;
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
  std::array<std::optional<bool>, Count>  observed_{};
  std::array<bool, Count>                 released_before_{};
};
} // namespace unity::input_detail
