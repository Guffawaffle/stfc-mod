#pragma once

#include <chrono>
#include <cstdint>

// The game may accept a selection asynchronously, or refuse it while the bar is hidden.
// Give the bar time to settle. Never keep requesting the same dock while the player is idle.
class DockSelectionRetry
{
public:
  using Clock = std::chrono::steady_clock;

  bool Due(int64_t fleet, int32_t index, Clock::time_point now, const auto& active)
  {
    using namespace std::chrono_literals;
    if (fleet != fleet_ || index != index_) {
      *this  = {};
      fleet_ = fleet;
      index_ = index;
    }
    if (finished_ || now < next_)
      return false;
    if (attempts_ == 3) {
      // One last chance if the bar was inactive during the initial attempts.
      next_ = now + 500ms;
      if (!active())
        return false;
      finished_ = true;
      return true;
    }
    ++attempts_;
    next_ = now + (attempts_ == 1 ? 300ms : 900ms);
    if (attempts_ == 3 && active())
      finished_ = true;
    return true;
  }

  void Confirm()
  { finished_ = true; }

private:
  int64_t           fleet_    = 0;
  int32_t           index_    = -1;
  int               attempts_ = 0;
  bool              finished_ = false;
  Clock::time_point next_{};
};
