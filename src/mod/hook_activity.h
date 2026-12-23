#pragma once

// Local, opt-in observations of existing hooks. Only Hit may run off the game thread.
// Callback counts are evidence of delivery, never proof that a feature had its intended effect.
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <format>
#include <string>

namespace hook_activity
{
enum class Id : uint8_t { Frame, Zoom, Pan, System, Fleets, Visibility, Lod, Tile, Queue, Count };
enum class View { Paused, System, Galaxy };
constexpr std::array names{"FrameTick",       "NavigationZoom", "NavigationPan", "ActiveSystem",     "FleetEvents",
                           "LabelVisibility", "LabelLOD",       "ShipTileClick", "QueueFleetState"};
constexpr size_t     Index(Id id)
{ return static_cast<size_t>(id); }
static_assert(names.size() == Index(Id::Count));

struct Observation {
  uint64_t calls     = 0;
  int64_t  last      = -1;
  bool     installed = false;
  bool     armed     = false;
  bool     warned    = false;
  uint32_t misses    = 0;
};

class Monitor
{
public:
  bool Installed(Id id, bool installed) noexcept
  {
    observations_[Index(id)].installed = installed;
    return installed;
  }

  bool Enabled() const noexcept
  { return enabled_.load(std::memory_order_relaxed); }

  void Enable(bool enabled) noexcept
  {
    if (enabled == Enabled())
      return;
    enabled_.store(false, std::memory_order_relaxed);
    Pause();
    for (size_t i = 0; i < names.size(); ++i) {
      counts_[i].store(0, std::memory_order_relaxed);
      observations_[i] = {.installed = observations_[i].installed};
    }
    enabled_.store(enabled, std::memory_order_relaxed);
  }

  void Hit(Id id) noexcept
  {
    if (Enabled())
      counts_[Index(id)].fetch_add(1, std::memory_order_relaxed);
  }

  // Independently observed HUD or camera changes, never inferred from time spent idle.
  void Expect(Id id) noexcept
  {
    if (Enabled() && view_ == View::System)
      ++expected_[Index(id)];
  }

  // Compare the visible HUD with the service callback even if the service itself went stale.
  // Keep only the previous system for comparison. It never appears in a snapshot.
  void ViewedSystem(int64_t system) noexcept
  {
    if (!Enabled() || view_ != View::System)
      return;
    if (system_ && system_ != system)
      Expect(Id::System);
    system_ = system;
  }

  void Pause() noexcept
  {
    view_     = View::Paused;
    previous_ = -1;
    system_   = 0;
    expected_ = {};
    for (auto& item : observations_) {
      item.armed = item.warned = false;
      item.misses              = 0;
    }
  }

  // One-second buckets give approximate last-seen times without reading a clock in event hooks.
  // Check for gaps every ten seconds, leaving a quiet window for late events.
  template <class Emit> void Sample(int64_t now, View view, Emit emit)
  {
    if (!Enabled())
      return;
    const bool gap   = SamplingGap(now);
    const bool reset = gap || view != view_;
    if (reset) {
      Pause();
      view_       = view;
      next_check_ = now + 10;
    }
    previous_ = now;
    for (size_t i = 0; i < names.size(); ++i) {
      auto&      item  = observations_[i];
      const auto count = counts_[i].load(std::memory_order_relaxed);
      if (count == item.calls)
        continue;
      item.calls   = count;
      // A hit before a stall can be indistinguishable from one on the first resumed tick.
      item.last    = gap ? -1 : now;
      item.armed   = !reset && view != View::Paused;
      item.misses  = 0;
      expected_[i] = 0;
      if (item.warned) {
        item.warned = false;
        emit(names[i], true, 0, 0);
      }
    }
    if (view == View::Paused || now < next_check_)
      return;
    next_check_       = now + 10;
    const auto active = [&](Id id) {
      const auto& item = observations_[Index(id)];
      return item.installed && item.armed && now - item.last <= 2;
    };
    for (const auto id : {Id::Frame, Id::Zoom, Id::System, Id::Visibility, Id::Lod}) {
      const auto i      = Index(id);
      auto&      item   = observations_[i];
      const auto missed = expected_[i];
      expected_[i]      = 0;
      if (!item.installed || !item.armed || item.warned)
        continue;
      const auto silence = now - item.last;
      bool       suspect = false;
      if (id == Id::Frame)
        suspect = silence >= 30 && (active(Id::Zoom) || active(Id::Pan));
      else if (id == Id::Zoom)
        suspect = silence >= 30 && active(Id::Frame) && active(Id::Pan);
      else if (view == View::System && active(Id::Frame) && active(Id::Zoom)) {
        suspect = silence >= 30 && item.misses >= 2;
        item.misses += missed;
      }
      if (suspect) {
        item.warned = true;
        emit(names[i], false, silence, item.misses);
      }
    }
  }

  std::string Snapshot(int64_t now) const
  {
    std::string result = Enabled() ? "monitor=on" : "monitor=off (installation only)";
    for (size_t i = 0; i < names.size(); ++i) {
      const auto& item = observations_[i];
      result += std::format(" | {}={}", names[i], item.installed ? "installed" : "not-installed");
      if (!Enabled() || !item.installed)
        continue;
      const auto count = counts_[i].load(std::memory_order_relaxed);
      result += std::format(" calls={} last=", count);
      if (!count)
        result += "never";
      else if (count != item.calls)
        result += SamplingGap(now) ? "unknown" : "pending";
      else
        result += item.last < 0 ? "unknown" : std::format("~{}s", now - item.last);
      if (item.warned)
        result += " suspect";
    }
    return result;
  }

private:
  bool SamplingGap(int64_t now) const noexcept
  { return previous_ < 0 || now - previous_ > 3; }

  std::atomic<bool>                               enabled_{false};
  std::array<std::atomic<uint64_t>, names.size()> counts_{};
  std::array<Observation, names.size()>           observations_{};
  std::array<uint32_t, names.size()>              expected_{};
  View                                            view_     = View::Paused;
  int64_t                                         previous_ = -1, next_check_ = 0, system_ = 0;
};

inline Monitor monitor;
inline int64_t Seconds() noexcept
{
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Map updates can still sample if ScreenManager.Update stops delivering. Game-thread only.
inline void (*sample)(int64_t) noexcept = nullptr;
inline void Pulse(Id id) noexcept
{
  if (!monitor.Enabled())
    return;
  monitor.Hit(id);
  static int64_t next = 0;
  const auto     now  = Seconds();
  if (sample && now >= next) {
    next = now + 1;
    sample(now);
  }
}
} // namespace hook_activity
