// Owns the per-frame keyboard snapshot and text-field focus.

#include <unity/input.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <optional>
#include <utility>

#if _WIN32
#include "input_windows.h"
#endif

namespace unity
{
namespace
{
#if _WIN32
  input_detail::WindowsHeldModifiers windows_modifiers;
  HWND                               foreground_game_window = nullptr;

  HWND ForegroundGameWindow()
  {
    const HWND foreground = GetForegroundWindow();
    DWORD      owner      = 0;
    if (!foreground || !GetWindowThreadProcessId(foreground, &owner) || owner != GetCurrentProcessId())
      return nullptr;
    return foreground;
  }

  std::optional<bool> ObserveWindowsModifier(int key)
  {
    if (!foreground_game_window || GetForegroundWindow() != foreground_game_window)
      return {};
    const bool held = GetAsyncKeyState(key) < 0;
    return GetForegroundWindow() == foreground_game_window ? std::optional{held} : std::nullopt;
  }
#endif

  constexpr std::array                  kModifiers{KeyCode::LeftAlt,      KeyCode::LeftControl,  KeyCode::LeftShift,
                                                   KeyCode::RightAlt,     KeyCode::RightControl, KeyCode::RightShift,
                                                   KeyCode::AltGr,        KeyCode::LeftCommand,  KeyCode::LeftWindows,
                                                   KeyCode::RightCommand, KeyCode::RightWindows};
  std::atomic<uint64_t> navigation_mouse_revision{1};
  std::atomic<Key::NavigationMousePoll> navigation_mouse_poll{nullptr};
  // On an idle frame anyKey is false and no key is asked about at all; otherwise each key is one internal call.
  // The optional members cache a read for the rest of the frame.
  struct Frame {
    int32_t                                 number   = -1;
    bool                                    any_held = false;
    bool                                    any_down = false;
    std::optional<il2cpp::CallResult<bool>> focused;
    std::optional<bool>                     modified;
    std::array<bool, 2>                     navigation_mouse{};
    uint64_t                                navigation_revision = 0;
    // Indexed [down][key].
    std::array<std::array<std::optional<bool>, std::to_underlying(KeyCode::Max)>, 2> keys{};
    bool Read(KeyCode key, bool down)
    {
      const auto button = std::to_underlying(key) - std::to_underlying(KeyCode::Mouse3);
      if (button >= 0 && button < 2 && navigation_mouse[button]
          && navigation_revision == navigation_mouse_revision.load(std::memory_order_acquire))
        return true;
      if (!(down ? any_down : any_held))
        return false;
      auto& value = keys[down][std::to_underlying(key)];
      if (!value)
        value = down ? Input::GetKeyDown(key) : Input::GetKey(key);
      return *value;
    }
  } frame;

  std::optional<bool> InputFocused(EventSystem* event_system)
  {
    if (!event_system)
      return false;
    const auto selection = event_system->TryCall<"get_currentSelectedGameObject", GameObject*>();
    if (!selection)
      return {};
    auto* selected = selection.value;
    if (!selected)
      return false;
    // EventSystem can retain a non-null managed wrapper after Unity destroys its native GameObject.
    // Only confirmed destruction skips the lookup; an unavailable liveness read preserves the existing path.
    const auto alive = TryAlive(selected);
    if (alive && !alive.value)
      return false;
    auto* type = TMP_InputField::Class::TypeObject();
    if (!type)
      return {};
    const auto field = selected->TryCall<"GetComponent", TMP_InputField*>(type);
    if (!field)
      return {};
    if (!field.value)
      return false;
    const auto focused = field.value->TryCall<"get_isFocused", bool>();
    return focused ? std::optional{focused.value} : std::nullopt;
  }
} // namespace

namespace Key
{
  void Poll()
  {
    // Without the frame count nothing is ever read: no key counts as pressed.
    const int32_t number = Time::frameCount();
    if (number < 0) {
#if _WIN32
      windows_modifiers.BeginFrame(false);
      foreground_game_window = nullptr;
#endif
      ClearNavigationMouse();
      return;
    }
    if (number == frame.number)
      return;
#if _WIN32
    windows_modifiers.BeginFrame(frame.number >= 0 && frame.number == number - 1);
#endif
    frame = {.number = number, .any_held = Input::anyKey(), .any_down = Input::anyKeyDown()};
#if _WIN32
    // Sample even when no shortcut was pressed in this frame, so a stale hold can clear before the next press.
    foreground_game_window = frame.any_held ? ForegroundGameWindow() : nullptr;
    if (foreground_game_window)
      for (const auto key : kModifiers)
        (void)Pressed(key);
#endif
    if (const auto producer = navigation_mouse_poll.load(std::memory_order_acquire))
      producer();
  }

  bool RegisterNavigationMousePoll(NavigationMousePoll producer) noexcept
  {
    if (!producer)
      return false;
    NavigationMousePoll expected = nullptr;
    return navigation_mouse_poll.compare_exchange_strong(expected, producer, std::memory_order_acq_rel)
           || expected == producer;
  }

  void PublishNavigationMouse(const std::array<bool, 2>& buttons, uint64_t revision)
  {
    if (frame.number < 0)
      return;
    frame.navigation_mouse    = buttons;
    frame.navigation_revision = revision;
  }

  void RetireNavigationMouse() noexcept
  { navigation_mouse_revision.fetch_add(1, std::memory_order_acq_rel); }

  uint64_t NavigationMouseRevision() noexcept
  { return navigation_mouse_revision.load(std::memory_order_acquire); }

  void ClearNavigationMouse() noexcept
  {
    RetireNavigationMouse();
    frame.navigation_mouse = {};
  }

  bool Pressed(KeyCode key)
  {
    const auto held = UnityPressed(key);
#if _WIN32
    // System UI can take focus between the press and release of a modifier, leaving Unity's hold set.
    return windows_modifiers.Confirm(key, held, ObserveWindowsModifier, Down);
#else
    return held;
#endif
  }

  bool UnityPressed(KeyCode key)
  { return frame.Read(key, false); }

  bool Down(KeyCode key)
  { return frame.Read(key, true); }

  bool IsModified()
  {
    if (!frame.modified)
      frame.modified = frame.any_held && std::ranges::any_of(kModifiers, Pressed);
    return *frame.modified;
  }

  bool IsInputFocused()
  {
    const auto focus = TryIsInputFocused();
    return !focus || focus.value;
  }

  il2cpp::CallResult<bool> TryIsInputFocused()
  {
    if (!frame.focused) {
      const auto event_system = EventSystem::Class::TryCall<"get_current", EventSystem*>();
      const auto focus        = event_system ? InputFocused(event_system.value) : std::nullopt;
      frame.focused           = focus ? il2cpp::CallResult<bool>{true, *focus} : il2cpp::CallResult<bool>{};
    }
    return *frame.focused;
  }

  il2cpp::CallResult<bool> ClearInputFocus()
  {
    il2cpp::CallResult<bool> cleared;
    const auto               event_system = EventSystem::Class::TryCall<"get_current", EventSystem*>();
    const auto               focus        = event_system ? InputFocused(event_system.value) : std::nullopt;
    if (focus) {
      if (!*focus)
        cleared = {true, false};
      else if (event_system.value->TryCall<"SetSelectedGameObject", void(GameObject*)>(nullptr))
        cleared = {true, true};
    }
    // Selection callbacks can focus another field. Re-read the actual focus on the next query this frame.
    frame.focused.reset();
    return cleared;
  }
} // namespace Key
} // namespace unity
