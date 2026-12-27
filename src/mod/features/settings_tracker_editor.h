#pragma once

#include "features/settings_preview.h"
#include "settings/tracker_appearance.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <array>
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

struct ModDialog;
namespace event_tracker
{
class Hud;
}

// The settings owner handles Apply, Back and cancellation. The sample has its own HUD and no game events.
class SettingsTrackerEditor final : public SettingsPreview
{
public:
  void Configure(ModDialog& dialog, std::shared_ptr<mod_settings::TrackerAppearance> draft);
  bool Click(std::string_view id) override;
  bool ReadControls() override;
  bool DismissPicker() override;
  void Status(std::string_view error) override;

private:
  bool Build(unity::Transform* body, il2cpp::Object* font);
  bool BuildChoices(unity::Transform* body, il2cpp::Object* font, mod_settings::TrackerControls::Tab tab);
  bool BuildPanel(unity::Transform* body, il2cpp::Object* font);
  bool OnCurrentTab(size_t index) const;
  bool Enabled(size_t index) const;
  bool Refresh();
  bool             Paint(bool advance = false);
  std::string_view Hint() const;

  // Each tab owns a contiguous range. Within a row the choices follow their enum order.
  static constexpr size_t kStrip    = size_t(EventTrackerLabels::kStripe) + 1;
  static constexpr size_t kCorners  = kStrip + size_t(EventTrackerStrip::kBand) + 1;
  static constexpr size_t kRail     = kCorners + 2;
  static constexpr size_t kPips     = kRail + 2;
  static constexpr size_t kProgress = kPips + size_t(EventTrackerPips::kProportional) + 1;
  static constexpr size_t kBorder   = kProgress + size_t(EventTrackerTaskProgress::kCount) + 1;
  static constexpr size_t kArtwork  = kBorder + 1;
  static constexpr size_t kPosition = kArtwork + 1;
  static constexpr size_t kButtons  = kPosition + size_t(EventTrackerNext::kTop) + 1;

  struct PickerView {
    il2cpp::GcHandle                button, counter, menu;
    std::vector<il2cpp::GcHandle>   options;
    std::array<il2cpp::GcHandle, 3> swatches;
    bool                            Build(unity::Transform* body, il2cpp::Object* font, bool skin);
    bool                            List(unity::Transform* body, bool skin);
    bool                            Show(std::span<const std::string_view> names, size_t selected, bool open);
  };
  mod_settings::TrackerControls controls_;
  PickerView                    style_, skin_;
  struct Page {
    il2cpp::GcHandle tab, content;
  };
  std::array<Page, mod_settings::TrackerControls::tabs.size()> pages_;
  il2cpp::GcHandle                                             backdrop_;

  std::shared_ptr<mod_settings::TrackerAppearance> draft_;
  std::shared_ptr<event_tracker::Hud>              preview_;
  std::array<il2cpp::GcHandle, kButtons>           buttons_;
  il2cpp::GcHandle                                 label_row_, rail_row_;
  il2cpp::GcHandle                                 sample_, font_, slider_, opacity_, status_, card_rows_, artwork_row_;
  il2cpp::GcHandle                                 rows_slider_, rows_label_, milestone_widths_, position_row_;
  bool                                             showing_error_ = false;
};
