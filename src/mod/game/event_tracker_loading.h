#pragma once

#include "ui.h"

namespace event_tracker_loading
{
// A completed section transition can leave a hidden loading canvas registered.
// Check the existing overlay without creating a ScreenManager during a scene change.
inline bool Clear()
{
  static const bool available = ScreenManager::Class::HasField<"_loadingScreen", CanvasController*>();
  auto*             screen    = ScreenManager::Existing();
  if (!available || !unity::Alive(screen))
    return false;
  auto*      overlay = screen->Field<"_loadingScreen", CanvasController*>();
  const auto alive   = unity::TryAlive(overlay);
  if (!alive || !alive.value)
    return alive.succeeded;
  const auto active = unity::TryActiveAndEnabled(overlay);
  if (!active || !active.value)
    return active.succeeded;
  const auto visible = overlay->TryCall<"get_Visible", bool()>();
  return visible && !visible.value;
}
} // namespace event_tracker_loading
