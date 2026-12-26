#pragma once

#include <cmath>
#include <optional>

// Recenter when the crew or the visible ship actions change. Waiting for the screen costs no geometry samples.
class ShipOfficerLayout
{
public:
  enum class Decision { Wait, Center, KeepNative };

  struct ActionVisibility {
    bool any = false, changed = false;

    void Observe(bool was_shown, bool shown)
    {
      any |= shown;
      changed |= was_shown != shown;
    }
    bool Changed() const
    { return any && changed; }
  };

  // A miner's Locate sits slightly below Recall. Exclude the next row of controls.
  static bool InActionRow(float top, float row_top, float height)
  { return top >= row_top - height / 2; }

  static bool FitsCanvas(float left, float right, float canvas_left, float canvas_right)
  {
    return std::isfinite(canvas_left) && std::isfinite(canvas_right) && canvas_left <= left && left < right
           && right <= canvas_right;
  }

  bool Pending() const
  { return frames_ > 0; }
  bool Due()
  { return Pending() && --frames_ == 0; }

  void Begin()
  {
    *this = {};
    WaitForScreen();
  }

  void WaitForScreen()
  {
    previous_.reset();
    frames_ = 5;
  }

  // Missing or clipped buttons can take longer to appear than two consecutive measurements.
  // Even the last permitted retry gets a fresh confirmation when a usable row appears.
  bool RetryMissing()
  {
    if (missing_ >= kMaxRetries)
      return false;
    ++missing_;
    WaitForScreen();
    return true;
  }

  Decision Measure(std::optional<float> shift)
  {
    if (!shift || !std::isfinite(*shift))
      return RetryMissing() ? Decision::Wait : Decision::KeepNative;
    if (previous_ && std::abs(*shift - *previous_) <= 1)
      return Decision::Center;
    if (moving_ >= kMaxRetries)
      return Decision::KeepNative;
    ++moving_;
    previous_ = shift;
    frames_   = 1;
    return Decision::Wait;
  }

private:
  static constexpr int kMaxRetries = 12;
  int                  frames_     = 0;
  int                  missing_    = 0;
  int                  moving_     = 0;
  std::optional<float> previous_;
};
