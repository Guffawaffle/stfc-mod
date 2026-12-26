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
  // A swap can show only Assign Officers until the frame after the first measurement.
  layout.Begin();
  TickToSample(layout);
  Check(layout.Measure(-63.5f) == Decision::Wait);
  Check(layout.Due() && layout.Measure(-63.5f) == Decision::Center);
  layout.Begin();
  TickToSample(layout);
  Check(layout.Measure(-63.5f) == Decision::Wait);
  Check(layout.Due() && layout.Measure(144) == Decision::Wait);
  Check(layout.Due() && layout.Measure(144) == Decision::Center);
  Check(!layout.Pending());

  // A canvas can finish its transition without another widget bind.
  for (const int frames : {59, 60, 64, 65, 80, 1000}) {
    layout.Begin();
    for (int i = 0; i < frames; ++i)
      if (layout.Due())
        layout.WaitForScreen();
    TickToSample(layout);
    Check(layout.Measure(144) == Decision::Wait);
    Check(layout.Due() && layout.Measure(144) == Decision::Center);
  }

  // The last retry can produce the first good sample. It still needs confirmation.
  layout.Begin();
  for (int i = 0; i < 12; ++i) {
    TickToSample(layout);
    Check(layout.Measure(std::nullopt) == Decision::Wait);
  }
  TickToSample(layout);
  Check(layout.Measure(144) == Decision::Wait);
  Check(layout.Due() && layout.Measure(144) == Decision::Center);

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
