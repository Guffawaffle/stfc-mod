#pragma once

#include <atomic>
#include <unity/ui.h>
#include <vector>

namespace dock_timer
{
inline constexpr float        kFleetTimerFontSize = 18.f;
inline constexpr unity::Color kFleetTimerColor{.82f, .91f, .96f, 1};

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

std::vector<Tile> FleetTiles(bool& complete);

inline bool PlaceFleetLabel(unity::RectTransform* rect, unity::Vector2 anchor, unity::Vector2 pivot,
                            unity::Vector2 size, unity::Vector2 position)
{
  return rect->TryCall<"set_anchorMin", void(unity::Vector2)>(anchor)
         && rect->TryCall<"set_anchorMax", void(unity::Vector2)>(anchor)
         && rect->TryCall<"set_pivot", void(unity::Vector2)>(pivot)
         && rect->TryCall<"set_sizeDelta", void(unity::Vector2)>(size)
         && rect->TryCall<"set_anchoredPosition", void(unity::Vector2)>(position)
         && rect->TryCall<"SetAsLastSibling", void>();
}
} // namespace dock_timer
