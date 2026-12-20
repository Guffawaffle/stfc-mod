#pragma once

#include "features/event_tracker_style.h"

#include <cstdint>

namespace mod_settings
{
// An editor owns its preview values until Apply. Never keep a reference into live Config across frames.
struct TrackerAppearance {
  EventTrackerStyle  style;
  EventTrackerSkin   skin;
  EventTrackerLabels labels;
  int32_t            opacity;
  bool               border, artwork;
};
} // namespace mod_settings
