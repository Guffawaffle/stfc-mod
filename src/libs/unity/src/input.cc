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
  constexpr std::array                  kModifiers{KeyCode::LeftAlt,      KeyCode::LeftControl,  KeyCode::LeftShift,
                                                   KeyCode::RightAlt,     KeyCode::RightControl, KeyCode::RightShift,
                                                   KeyCode::AltGr,        KeyCode::LeftCommand,  KeyCode::LeftWindows,
                                                   KeyCode::RightCommand, KeyCode::RightWindows};
  std::atomic<uint64_t>                 navigation_mouse_revision{1};
  std::atomic<Key::NavigationMousePoll> navigation_mouse_poll{nullptr};
  int32_t                               text_input_frame = -1;
  struct EarlyFocus {
    int32_t                  number = -1;
    il2cpp::CallResult<bool> focused;
  } early_focus;
  // On an idle frame anyKey is false and no key is asked about at all; otherwise each key is one internal call.
  // The optional members cache a read for the rest of the frame.
  struct Frame {
    int32_t                                 number   = -1;
    bool                                    any_held = false;
    bool                                    any_down = false;
    std::optional<il2cpp::CallResult<bool>> focused;
    std::optional<bool>                     modified;
#if _WIN32
    std::optional<bool> can_clear_modifier;
#endif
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

#if _WIN32
  input_detail::WindowsModifierReleases windows_modifier_releases;

  void PollWindowsModifierReleases(bool consecutive)
  {
    windows_modifier_releases.BeginFrame(consecutive);
    if (!frame.any_held)
      return;
    const HWND foreground = GetForegroundWindow();
    DWORD      owner      = 0;
    if (!foreground || !GetWindowThreadProcessId(foreground, &owner) || owner != GetCurrentProcessId())
      return;

    const auto released = [foreground](int key) {
      return GetForegroundWindow() == foreground && GetAsyncKeyState(key) >= 0 && GetForegroundWindow() == foreground;
    };
    // Collect release evidence between shortcut presses so the next press can work after system UI closes.
    for (const auto key : kModifiers)
      if (Key::Pressed(key))
        windows_modifier_releases.Observe(key, released, Key::Down);
  }
#endif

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

  il2cpp::CallResult<bool> ReadInputFocus()
  {
    const auto event_system = EventSystem::Class::TryCall<"get_current", EventSystem*>();
    const auto focus        = event_system ? InputFocused(event_system.value) : std::nullopt;
    return focus ? il2cpp::CallResult<bool>{true, *focus} : il2cpp::CallResult<bool>{};
  }
} // namespace

namespace Key
{
  void Poll()
  {
    // Without the frame count nothing is ever read: no key counts as pressed.
    const int32_t number = Time::frameCount();
    if (number < 0) {
      ClearNavigationMouse();
      return;
    }
    if (number == frame.number)
      return;
#if _WIN32
    const bool consecutive = frame.number >= 0 && frame.number == number - 1;
#endif
    frame = {.number = number, .any_held = Input::anyKey(), .any_down = Input::anyKeyDown()};
    if (early_focus.number == number)
      frame.focused = early_focus.focused;
#if _WIN32
    PollWindowsModifierReleases(consecutive);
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
  { return frame.Read(key, false); }

  bool Down(KeyCode key)
  { return frame.Read(key, true); }

  bool ModifierHeld(KeyCode key)
  {
    const bool held = Pressed(key);
#if _WIN32
    if (!held)
      return false;
    const auto can_clear = [] {
      if (!frame.can_clear_modifier) {
        // Sticky Keys can hold a modifier logically after the physical key is released.
        STICKYKEYS sticky_keys{.cbSize = sizeof(STICKYKEYS)};
        frame.can_clear_modifier = SystemParametersInfoW(SPI_GETSTICKYKEYS, sticky_keys.cbSize, &sticky_keys, 0)
                                   && !(sticky_keys.dwFlags & SKF_STICKYKEYSON);
      }
      return *frame.can_clear_modifier;
    };
    if (windows_modifier_releases.ShouldSuppress(key, can_clear))
      return false;
#endif
    return held;
  }

  bool IsModified()
  {
    if (!frame.modified)
      frame.modified = frame.any_held && std::ranges::any_of(kModifiers, ModifierHeld);
    return *frame.modified;
  }

  bool IsInputFocused()
  {
    const auto focus = TryIsInputFocused();
    return !focus || focus.value;
  }

  il2cpp::CallResult<bool> TryIsInputFocused()
  {
    if (!frame.focused)
      frame.focused = ReadInputFocus();
    return *frame.focused;
  }

  void TextInputSubmitted(bool physical)
  {
    const int32_t number = Time::frameCount();
    text_input_frame     = number;
    if (!physical || number < 0)
      return;
    // A physical Enter previously seeded the shortcut focus cache. Preserve that observation without sampling
    // the rest of the keyboard ahead of the normal poll.
    if (frame.number == number)
      (void)TryIsInputFocused();
    else if (early_focus.number != number)
      early_focus = {.number = number, .focused = ReadInputFocus()};
  }

  bool TextInputOwnsEnter()
  { return frame.number >= 0 && text_input_frame == frame.number; }

  il2cpp::CallResult<bool> CheckInputFocus(int32_t frame_number)
  {
    if (frame_number < 0)
      return {};
    if (text_input_frame == frame_number)
      return {true, true};
    const bool polled = frame.number == frame_number;
    if (polled && frame.focused && (!*frame.focused || frame.focused->value))
      return *frame.focused;
    // A cached negative can predate focus acquired this frame. Keep a positive or failed read
    // for later shortcuts too, without replacing an existing shortcut snapshot.
    const auto focus = ReadInputFocus();
    if (!focus || focus.value) {
      text_input_frame = frame_number;
      if (polled && !frame.focused)
        frame.focused = focus;
      else if (!polled && early_focus.number != frame_number)
        early_focus = {.number = frame_number, .focused = focus};
    }
    return focus;
  }

  il2cpp::CallResult<bool> ClearInputFocus()
  {
    il2cpp::CallResult<bool> cleared;
    const auto               event_system = EventSystem::Class::TryCall<"get_current", EventSystem*>();
    const auto               focus        = event_system ? InputFocused(event_system.value) : std::nullopt;
    if (focus) {
      if (!*focus)
        cleared = {true, false};
      else {
        text_input_frame = Time::frameCount();
        if (event_system.value->TryCall<"SetSelectedGameObject", void(GameObject*)>(nullptr))
          cleared = {true, true};
      }
    }
    // Selection callbacks can focus another field. Re-read the actual focus on the next query this frame.
    frame.focused.reset();
    return cleared;
  }
} // namespace Key
} // namespace unity
