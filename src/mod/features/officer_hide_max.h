#pragma once

#include "game/inventory.h"

namespace officer_hide_max
{
// The showcase receives the roster's context and an index into its sorted list.
// Sorting the outgoing context again would change which officer that index selects.
inline void UpdateRoster(il2cpp::GcHandle& filtered, bool& applied, OfficerInventorySectionContext* roster, bool hide)
{
  if (!roster) {
    // Stop filtering future sorts. Remember the list weakly so a disabled checkbox
    // can restore it when the roster itself is visible again.
    applied = false;
    return;
  }
  const bool same = filtered.Get() == roster;
  if (!hide) {
    applied = false;
    filtered.Reset();
    if (same && unity::Alive(roster))
      roster->Sort();
    return;
  }
  if (!same) {
    applied  = false;
    filtered = il2cpp::GcHandle::Weak(roster);
  }
  if (!applied && filtered.Get() == roster && unity::Alive(roster)) {
    applied = true;
    roster->Sort();
  }
}
} // namespace officer_hide_max
