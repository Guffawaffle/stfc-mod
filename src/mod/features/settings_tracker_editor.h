#pragma once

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
class SettingsTrackerEditor
{
public:
  void Configure(ModDialog& dialog, std::shared_ptr<mod_settings::TrackerAppearance> draft);
  bool Click(std::string_view id);
  bool ReadControls();
  bool DismissPicker();
  void Status(std::string_view error);

private:
  bool Build(unity::Transform* body, il2cpp::Object* font);
  bool BuildLayout(unity::Transform* body, il2cpp::Object* font);
  bool BuildPanel(unity::Transform* body, il2cpp::Object* font);
  bool Enabled(size_t index) const;
  bool Refresh();
  bool Paint();

  // Each group follows its enum order, then the Square/Rounded pair and two switches.
  static constexpr size_t kPips    = size_t(EventTrackerLabels::kStripe) + 1;
  static constexpr size_t kStrip   = kPips + size_t(EventTrackerPips::kProportional) + 1;
  static constexpr size_t kCorners = kStrip + size_t(EventTrackerStrip::kBand) + 1;
  static constexpr size_t kBorder  = kCorners + 2;
  static constexpr size_t kArtwork = kBorder + 1;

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
  il2cpp::GcHandle              layout_, panel_, layout_tab_, panel_tab_, backdrop_;

  std::shared_ptr<mod_settings::TrackerAppearance> draft_;
  std::shared_ptr<event_tracker::Hud>              preview_;
  std::array<il2cpp::GcHandle, kArtwork + 1>       buttons_;
  il2cpp::GcHandle                                 sample_, font_, slider_, opacity_, status_;
};
