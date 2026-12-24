#pragma once

#include "features/event_tracker_style.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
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

  int32_t          rows          = 0;
  EventTrackerNext next_position = EventTrackerNext::kBottom;
  bool             phd_filled    = false;

  // Auto fits the preview pane. A numeric limit illustrates a full page, scaled down if necessary.
  event_tracker::Page SamplePage(size_t total, float height, const event_tracker::Page& page, size_t last_limit,
                                 bool advance, auto deadline) const
  {
    const size_t limit    = rows;
    const size_t selected = limit != last_limit ? 0 : advance ? page.Next(total) : page.selected;
    return event_tracker::FitPage(style, limit, total, limit ? std::numeric_limits<float>::max() : height, selected,
                                  deadline);
  }

  constexpr bool HasArtwork() const
  { return skin == EventTrackerSkin::kMjHat; }

  constexpr std::optional<EventTrackerTaskProgress> SharedProgress() const
  { return event_tracker::CardProgress{pips, daily_progress, at_progress}.SharedMode(); }

  constexpr void SetProgress(EventTrackerTaskProgress mode)
  {
    daily_progress = at_progress = mode;
    if (mode == EventTrackerTaskProgress::kBar && pips == EventTrackerPips::kFraction)
      pips = EventTrackerPips::kEqual;
  }

  constexpr bool ShowMilestoneWidths() const
  { return event_tracker::IsCardStyle(style) && SharedProgress() == EventTrackerTaskProgress::kBar; }
};

// Transient editor navigation never becomes part of the saved appearance.
struct TrackerControls {
  enum class Picker { None, Style, Skin };
  enum class Tab { Layout, Progress, Panel, Pages };
  Picker picker = Picker::None;
  Tab    tab    = Tab::Layout;

  static constexpr auto tabs = std::to_array<std::string_view>({"Layout", "Progress", "Panel", "Pages"});

  static constexpr auto styles =
      std::to_array<std::string_view>({"Compact", "Detailed", "Slim", "Grouped", "Cards", "PhD", "PhD Classic"});
  static constexpr auto skins = std::to_array<std::string_view>({"Default", "MJ_Hat", "Green", "Picard"});
  static_assert(styles.size() == size_t(EventTrackerStyle::kPhDClassic) + 1);
  static_assert(skins.size() == size_t(EventTrackerSkin::kPicard) + 1);

  static constexpr bool Visible(const TrackerAppearance& draft, Tab page)
  {
    if (page == Tab::Layout)
      return event_tracker::IsGrouped(draft.style) && draft.style != EventTrackerStyle::kPhDClassic;
    return page == Tab::Panel || page == Tab::Pages || event_tracker::IsCardStyle(draft.style);
  }

  void SelectVisibleTab(const TrackerAppearance& draft)
  {
    if (!Visible(draft, tab))
      tab = Visible(draft, Tab::Layout) ? Tab::Layout : Visible(draft, Tab::Progress) ? Tab::Progress : Tab::Panel;
  }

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
    if (const auto page = std::ranges::find(tabs, id); page != tabs.end()) {
      const auto requested = Tab(page - tabs.begin());
      if (Visible(draft, requested))
        tab = requested;
    } else if (id == "Style" || id == "Skin") {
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
    SelectVisibleTab(draft);
    return true;
  }
};
} // namespace mod_settings
