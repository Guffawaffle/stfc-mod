#pragma once

#include "features/event_tracker_style.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace mod_settings
{
// An editor owns its preview values until Apply. Never keep a reference into live Config across frames.
struct TrackerAppearance {
  EventTrackerStyle  style;
  EventTrackerSkin   skin;
  EventTrackerLabels labels;
  int32_t            opacity;
  bool               border, artwork;
  EventTrackerStrip  strip   = EventTrackerStrip::kLine;
  bool               rounded = true;
  EventTrackerPips   pips    = EventTrackerPips::kEqual;
  EventTrackerTaskProgress daily_progress = EventTrackerTaskProgress::kBar;
  EventTrackerTaskProgress at_progress    = EventTrackerTaskProgress::kBar;
  EventTrackerSlbTarget    slb_target     = EventTrackerSlbTarget::kLeader;

  constexpr std::optional<EventTrackerTaskProgress> SharedProgress() const
  { return event_tracker::CardProgress{pips, daily_progress, at_progress}.SharedMode(); }

  constexpr void SetProgress(EventTrackerTaskProgress mode)
  { daily_progress = at_progress = mode; }
};

// Transient editor navigation never becomes part of the saved appearance.
struct TrackerControls {
  enum class Picker { None, Style, Skin };
  enum class Tab { Layout, Progress, Panel };
  Picker picker = Picker::None;
  Tab    tab    = Tab::Layout;

  static constexpr auto tabs = std::to_array<std::string_view>({"Layout", "Progress", "Panel"});

  static constexpr auto styles = std::to_array<std::string_view>({"Compact", "Detailed", "Slim", "Grouped", "Cards"});
  static constexpr auto skins  = std::to_array<std::string_view>({"Default", "MJ_Hat", "PhD"});
  static_assert(styles.size() == size_t(EventTrackerStyle::kCards) + 1);
  static_assert(skins.size() == size_t(EventTrackerSkin::kPhD) + 1);

  bool Dismiss()
  {
    if (picker == Picker::None)
      return false;
    picker = Picker::None;
    return true;
  }

  bool Navigate(TrackerAppearance& draft, std::string_view id)
  {
    const auto open = picker;
    picker          = Picker::None;
    if (const auto page = std::ranges::find(tabs, id); page != tabs.end())
      tab = Tab(page - tabs.begin());
    else if (id == "Style" || id == "Skin") {
      const auto next = id == "Style" ? Picker::Style : Picker::Skin;
      if (open != next)
        picker = next;
    } else if (id == "StylePrev" || id == "StyleNext")
      draft.style =
          EventTrackerStyle((size_t(draft.style) + (id == "StyleNext" ? 1 : styles.size() - 1)) % styles.size());
    else if (id == "SkinPrev" || id == "SkinNext")
      draft.skin = EventTrackerSkin((size_t(draft.skin) + (id == "SkinNext" ? 1 : skins.size() - 1)) % skins.size());
    else if (const auto it = std::ranges::find(styles, id); open == Picker::Style && it != styles.end())
      draft.style = EventTrackerStyle(it - styles.begin());
    else if (const auto skin = std::ranges::find(skins, id); open == Picker::Skin && skin != skins.end())
      draft.skin = EventTrackerSkin(skin - skins.begin());
    else
      return false;
    return true;
  }
};
} // namespace mod_settings
