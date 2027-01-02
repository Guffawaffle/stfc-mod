#pragma once

#include <atomic>
#include <unity/ui.h>
#include <vector>

namespace dock_timer
{
// Borrow the existing fleet bar bindings. Snapshots only live for a single
// reconciliation and never keep a pooled widget bound to an old ship.
struct Tile {
  il2cpp::GcHandle fleet, body;
  bool             selected{}, opc{};
};

inline std::atomic<bool> views_dirty{};
inline void              ViewsChanged()
{ views_dirty.store(true, std::memory_order_release); }

inline bool TakeViewsChanged()
{ return views_dirty.load(std::memory_order_acquire) && views_dirty.exchange(false); }

std::vector<Tile> FleetTiles();
} // namespace dock_timer
