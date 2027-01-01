#pragma once

// Canvas ownership and TMP selection shared by the game's search shortcut and Settings.
#include "ui.h"

namespace search_focus
{
// Passive notifications can be visible above the active screen. Ignore the persistent HUD.
// When requested, report the blocking layer, or the last passive layer on success.
inline il2cpp::CallResult<CanvasController*> BlockingOverlay(int* observed_priority = nullptr)
{
  if (observed_priority)
    *observed_priority = 0;
  for (const auto priority : {6, 5, 4, 3, 2}) { // Debug, Error, Loading, Tutorial, Dialog
    const auto top = ScreenManager::TryGetTopCanvas(priority, true);
    if (observed_priority && (!top || top.value))
      *observed_priority = priority;
    if (!top)
      return {};
    if (!top.value)
      continue;
    const auto exclusive = top.value->TryExclusiveInput();
    if (!exclusive)
      return {};
    if (exclusive.value)
      return top;
  }
  return {true, nullptr};
}

inline bool Ready(CanvasController* canvas)
{
  if (!canvas || !canvas->Visible())
    return false;
  const auto moving = canvas->TryCall<"get_InTransition", bool>();
  return moving && !moving.value;
}

inline CanvasController* Foreground()
{
  auto top = BlockingOverlay();
  if (top && !top.value)
    top = ScreenManager::TryGetTopCanvas(0, true);
  return top && Ready(top.value) ? top.value : nullptr;
}

template <typename Current> bool Activate(unity::TMP_InputField* input, unity::GameObject* field, Current current)
{
  auto* events = unity::EventSystem::current();
  if (!events || !input || !field || !events->TryCall<"SetSelectedGameObject", void(unity::GameObject*)>(field))
    return false;
  // Selecting can rebind the screen. TMP itself may defer isFocused until LateUpdate.
  return current() && unity::EventSystem::current() == events && events->currentSelectedGameObject() == field
         && input->TryCall<"ActivateInputField", void()>();
}
} // namespace search_focus
