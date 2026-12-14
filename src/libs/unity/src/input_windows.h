#pragma once

#include <Windows.h>
#include <array>
#include <cstddef>
#include <optional>
#include <unity/input.h>

namespace unity::input_detail
{
// Unity owns key identity. Windows only supplies release evidence for the corresponding physical key.
class WindowsModifierReleases
{
public:
  void BeginFrame(bool consecutive)
  {
    for (std::size_t slot = 0; slot < Count; ++slot)
      released_before_[slot] = consecutive && released_[slot] == true;
    released_ = {};
  }

  template <typename Released, typename Down> void Observe(KeyCode key, Released released, Down down)
  {
    const auto slot = ModifierSlot(key);
    if (slot == Count)
      return;
    auto& sample = released_[slot];
    if (!sample)
      sample = released(kVirtualKeys[slot]);
    // A release can follow a valid Unity chord in the same frame (for example Ctrl+Space).
    // Require two consecutive release samples and keep a new Unity press, even if Windows is already up.
    if (*sample && released_before_[slot] && down(key))
      sample = false;
  }

  template <typename CanClear> bool ShouldSuppress(KeyCode key, CanClear can_clear) const
  {
    const auto slot = ModifierSlot(key);
    return slot != Count && released_before_[slot] && released_[slot] == true && can_clear();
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
  std::array<std::optional<bool>, Count>  released_{};
  std::array<bool, Count>                 released_before_{};
};
} // namespace unity::input_detail
