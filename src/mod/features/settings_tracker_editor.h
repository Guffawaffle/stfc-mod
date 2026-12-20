#pragma once

#include "settings/tracker_appearance.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string_view>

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
  bool ReadOpacity();
  void Status(std::string_view error);

private:
  bool Build(unity::Transform* body, il2cpp::Object* font);
  bool Refresh();
  bool Paint();

  // Style, skin and label buttons follow their persisted enum order, then the two switches.
  static constexpr size_t kSkin    = size_t(EventTrackerStyle::kCards) + 1;
  static constexpr size_t kLabels  = kSkin + size_t(EventTrackerSkin::kQuasel) + 1;
  static constexpr size_t kBorder  = kLabels + size_t(EventTrackerLabels::kStripe) + 1;
  static constexpr size_t kArtwork = kBorder + 1;

  std::shared_ptr<mod_settings::TrackerAppearance> draft_;
  std::shared_ptr<event_tracker::Hud>              preview_;
  std::array<il2cpp::GcHandle, kArtwork + 1>       buttons_;
  il2cpp::GcHandle                                 sample_, font_, slider_, opacity_, status_;
};
