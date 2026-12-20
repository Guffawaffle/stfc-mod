#pragma once

// Game-independent officer inspection state, UI readiness retry and pointer ownership.

#include <cmath>
#include <cstdint>

namespace officer_preview
{
// Only missing readiness before UI/callback allocation is retryable.
enum class UiAcquireResult { kReady, kNotReady, kFailed };

class UiRetry
{
public:
  // Each spawn/reload gets up to eight readiness attempts, one second apart.
  void Reset()
  {
    ++generation_;
    remaining_ = 8;
    next_      = 0;
    ready_     = false;
  }
  bool ready() const
  { return ready_; }
  template <class Acquire> void Tick(double now, Acquire&& acquire)
  {
    if (!remaining_ || !std::isfinite(now) || now < next_)
      return;
    --remaining_;
    next_                 = now + 1;
    const auto generation = generation_;
    const auto result     = acquire();
    // Acquisition can synchronously re-arm the state through a reload.
    if (generation == generation_ && result != UiAcquireResult::kNotReady) {
      ready_     = result == UiAcquireResult::kReady;
      remaining_ = 0;
    }
  }

private:
  double   next_      = 0;
  uint32_t remaining_ = 8, generation_ = 0;
  bool     ready_ = false;
};

struct View {
  float yaw = 0;
};

struct Input {
  float  x = 0, y = 0, width = 1;
  double now      = 0;
  bool   eligible = false, left_held = false;
  bool   right_down = false, right_held = false, right_up = false;
};

class Gesture
{
public:
  void Cancel()
  {
    captured_   = false;
    dragging_   = false;
    last_click_ = -1;
  }
  bool active() const
  { return captured_; }
  bool Tick(View& view, const Input& input)
  {
    if (!std::isfinite(input.x) || !std::isfinite(input.y) || !std::isfinite(input.now) || !std::isfinite(input.width)
        || input.width <= 0 || !std::isfinite(view.yaw) || input.left_held)
      return Cancel(), false;
    bool changed = false;
    if (!captured_ && input.eligible && input.right_down && input.right_held) {
      captured_ = true;
      start_x_ = last_x_ = input.x;
      start_y_           = input.y;
      dragging_          = false;
    }
    if (!captured_)
      return changed;
    const auto dx = static_cast<double>(input.x) - start_x_, dy = static_cast<double>(input.y) - start_y_;
    if (!dragging_ && dx * dx + dy * dy >= 36) {
      dragging_   = true;
      last_click_ = -1;
    }
    if (input.right_held && dragging_) {
      const auto step_x = static_cast<double>(input.x) - last_x_;
      view.yaw          = static_cast<float>(std::remainder(view.yaw - step_x * 360 / input.width, 360.0));
      changed           = true;
    }
    last_x_ = input.x;
    if (!input.right_held) {
      if (input.right_up && !dragging_) {
        const auto cx = static_cast<double>(input.x) - click_x_, cy = static_cast<double>(input.y) - click_y_;
        const auto elapsed = input.now - last_click_;
        if (last_click_ >= 0 && elapsed >= 0 && elapsed <= .32 && cx * cx + cy * cy <= 144) {
          view        = {};
          changed     = true;
          last_click_ = -1;
        } else {
          last_click_ = input.now;
          click_x_    = input.x;
          click_y_    = input.y;
        }
      } else
        last_click_ = -1;
      captured_ = false;
      dragging_ = false;
    }
    return changed;
  }

private:
  bool   captured_ = false, dragging_ = false;
  float  start_x_ = 0, start_y_ = 0, last_x_ = 0, click_x_ = 0, click_y_ = 0;
  double last_click_ = -1;
};
} // namespace officer_preview
