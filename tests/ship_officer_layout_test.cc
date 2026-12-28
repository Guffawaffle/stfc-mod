// Local fixture. Compile with C++23 and -Isrc/mod.
#include "features/ship_officer_layout.h"

#include <cstdlib>
#include <limits>

namespace
{
using Decision = ShipOfficerLayout::Decision;

void Check(bool condition)
{
  if (!condition)
    std::abort();
}

void TickToSample(ShipOfficerLayout& layout)
{
  for (int i = 0; i < 5; ++i)
    if (layout.Due())
      return;
  std::abort();
}
} // namespace

int main()
{
  using Seat = ShipOfficerLayout::Seat;
  // Seven empty slots on D, one officer on B, mixed locks on C. A stale
  // officer in a locked seat must never resurrect a portrait or its rarity.
  const auto empty  = Seat::For(false, false, 45);
  const auto filled = Seat::For(true, false, 45);
  const auto locked = Seat::For(true, true, 45);
  Check(!empty.portrait && !empty.level && empty == Seat::For(false, false, 55));
  Check(filled.portrait && !filled.level && filled != empty);
  Check(!locked.portrait && locked.level == 45 && locked != empty);
  Check(locked == Seat::For(false, true, 45) && locked != Seat::For(false, true, 55));
  Check(ShipOfficerLayout::ReuseRow(true, true, 7, 7));
  Check(!ShipOfficerLayout::ReuseRow(false, true, 7, 7));
  Check(!ShipOfficerLayout::ReuseRow(true, false, 7, 7));
  Check(!ShipOfficerLayout::ReuseRow(true, true, 7, 4));
  Check(!ShipOfficerLayout::ReuseRow(true, true, 0, 0));

  // A dock can change deployment state without rebinding the crew. Leave
  // deployed and unknown ships to the game's individual portrait handlers.
  ShipOfficerLayout::BridgeInput bridge_input;
  int                            writes    = 0;
  bool                           intercept = true;
  auto                           target    = [&](bool value) {
    intercept = value;
    ++writes;
  };
  bridge_input.Refresh(true, target);
  Check(!intercept && writes == 1);
  bridge_input.Refresh(true, target);
  Check(!intercept && writes == 1);
  bridge_input.Refresh(false, target);
  Check(intercept && writes == 2);
  bridge_input.Refresh(true, target);
  Check(!intercept && writes == 3);
  bridge_input.Refresh(false, target);
  bridge_input.Refresh(std::nullopt, target);
  Check(!intercept && writes == 5);

  // A newly bound tile gets its first animation pass before the first probe.
  // Once revealed there is no more animation work, even if the row stays open.
  ShipOfficerLayout::TileReveal reveal;
  int                           probes        = 0;
  auto                          transitioning = [&] { return ++probes < 3; };
  Check(!reveal.Ready(transitioning) && probes == 0);
  reveal.Bound();
  Check(!reveal.Ready(transitioning));
  Check(!reveal.Ready(transitioning));
  Check(reveal.Ready(transitioning));
  Check(!reveal.Ready(transitioning) && probes == 3);
  reveal.Bound();
  Check(reveal.Ready([] { return false; }));
  reveal.Bound();
  for (int i = 1; i < ShipOfficerLayout::TileReveal::max_wait; ++i)
    Check(!reveal.Ready([] { return true; }));
  Check(reveal.Ready([] { return true; }));
  reveal.Bound();
  reveal = {};
  Check(!reveal.Ready(transitioning) && probes == 3);

  // Bridge hit area stays on the portraits even for a hull with no lower
  // seats. The lower row can be narrower or wider, but shares the same center.
  constexpr ShipOfficerLayout::Cover bridge{-190, 100, 340, 110};
  for (std::size_t count : {0, 1, 7, 9}) {
    const auto area = ShipOfficerLayout::OfficerCover(bridge, count, 45, 45, 4, 20);
    Check(area.left + area.width / 2 == bridge.left + bridge.width / 2);
    if (count == 0) {
      Check(area.width == bridge.width && area.top == bridge.top && area.height == bridge.height);
    } else {
      Check(area.width == 49 * count - 4 && area.height == 45);
      Check(area.top + 20 == bridge.top - bridge.height);
    }
  }

  Check(ShipOfficerLayout::InActionRow(95, 100, 40));
  Check(!ShipOfficerLayout::InActionRow(59, 100, 40));
  ShipOfficerLayout::ActionVisibility hidden;
  hidden.Observe(true, false);
  hidden.Observe(false, false);
  Check(!hidden.Changed());
  ShipOfficerLayout::ActionVisibility docked;
  docked.Observe(true, true);
  docked.Observe(false, false);
  Check(!docked.Changed());
  docked.Observe(false, true);
  Check(docked.Changed());
  ShipOfficerLayout::ActionVisibility departed;
  departed.Observe(true, true);
  departed.Observe(true, false);
  Check(departed.Changed());

  // The proposed center can stay clipped for several frames while the canvas has no usable bounds.
  Check(ShipOfficerLayout::FitsCanvas(577, 961, 0, 1984));
  Check(!ShipOfficerLayout::FitsCanvas(-15, 369, 0, 1984));
  Check(!ShipOfficerLayout::FitsCanvas(1650, 2034, 0, 1984));
  Check(!ShipOfficerLayout::FitsCanvas(577, 961, 0, 0));
  Check(!ShipOfficerLayout::FitsCanvas(577, 961, 0, std::numeric_limits<float>::infinity()));
  Check(!ShipOfficerLayout::FitsCanvas(577, 961, 0, std::numeric_limits<float>::quiet_NaN()));

  ShipOfficerLayout layout;
  // Leaving Details can hide a single action before the whole screen fades.
  // A real change persists, while a hidden view or a new ship resets the sample.
  Check(!layout.ConfirmActionChange(departed.Changed()));
  Check(!layout.ConfirmActionChange(hidden.Changed()));
  Check(!layout.ConfirmActionChange(docked.Changed()));
  Check(layout.ConfirmActionChange(docked.Changed()));
  Check(!layout.ConfirmActionChange(departed.Changed()));
  layout.Begin();
  Check(!layout.ConfirmActionChange(departed.Changed()));

  // A swap can show only Assign Officers until the frame after the first measurement.
  layout.Begin();
  TickToSample(layout);
  Check(layout.Measure(-63.5f) == Decision::Wait);
  Check(layout.Due() && layout.Measure(-63.5f) == Decision::Center);
  layout.Begin();
  TickToSample(layout);
  Check(layout.Measure(-63.5f) == Decision::Wait);
  Check(layout.Due() && layout.Measure(144.0f) == Decision::Wait);
  Check(layout.Due() && layout.Measure(144.0f) == Decision::Center);
  Check(!layout.Pending());

  // A canvas can finish its transition without another widget bind.
  for (const int frames : {59, 60, 64, 65, 80, 1000}) {
    layout.Begin();
    for (int i = 0; i < frames; ++i)
      if (layout.Due())
        layout.WaitForScreen();
    TickToSample(layout);
    Check(layout.Measure(144.0f) == Decision::Wait);
    Check(layout.Due() && layout.Measure(144.0f) == Decision::Center);
  }

  // The last retry can produce the first good sample. It still needs confirmation.
  layout.Begin();
  for (int i = 0; i < 12; ++i) {
    TickToSample(layout);
    Check(layout.Measure(std::nullopt) == Decision::Wait);
  }
  TickToSample(layout);
  Check(layout.Measure(144.0f) == Decision::Wait);
  Check(layout.Due() && layout.Measure(144.0f) == Decision::Center);

  // Do not keep scanning a visible view that has no usable anchor.
  for (bool missing : {true, false}) {
    layout.Begin();
    auto decision = Decision::Wait;
    for (int i = 0; i < 100 && layout.Pending(); ++i)
      if (layout.Due())
        decision = layout.Measure(missing ? std::nullopt : std::optional{float(i * 4)});
    Check(!layout.Pending() && decision == Decision::KeepNative);
  }
}
