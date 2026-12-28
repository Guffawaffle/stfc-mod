#pragma once

#include <cmath>
#include <cstddef>
#include <optional>

// Recenter when the crew or the visible ship actions change. Waiting for the screen costs no geometry samples.
class ShipOfficerLayout
{
public:
  enum class Decision { Wait, Center, KeepNative };

  // A locked seat can still carry an old officer after a ship swap.
  // Only an occupied, unlocked seat gets an animated portrait.
  struct Seat {
    bool portrait;
    int  level;

    static Seat For(bool occupied, bool locked, int unlock)
    { return {occupied && !locked, locked ? unlock : 0}; }
    bool operator==(const Seat&) const = default;
  };

  static bool ReuseRow(bool placed, bool current, std::size_t slots, std::size_t next)
  { return placed && current && slots != 0 && slots == next; }

  // A deployed ship owns its portrait clicks (including Officer Locked).
  // An unreadable deployment state must also leave input with the game.
  struct BridgeInput {
    std::optional<bool> intercept;

    static bool Assign(std::optional<bool> deployed)
    { return deployed && !*deployed; }

    void Refresh(std::optional<bool> deployed, const auto& set_target)
    {
      const bool next = Assign(deployed);
      if (intercept != next)
        intercept = set_target(next) ? std::optional{next} : std::nullopt;
    }
  };

  // Let Unity run Start before binding, then give the portraits one update
  // before showing the row. Their ongoing rarity animations can play in view.
  struct TileReveal {
    enum class Step { Idle, Start, Bind, Show };
    Step next = Step::Idle;

    void Prepared()
    { next = Step::Start; }
    void Bound()
    { next = Step::Show; }
    Step Tick()
    {
      if (next == Step::Idle)
        return Step::Idle;
      const auto current = next;
      next               = current == Step::Start ? Step::Bind : Step::Idle;
      return current;
    }
  };

  // The lower row and the bridge have separate hit rectangles. A hull
  // with no lower seats needs only the bridge.
  struct Cover {
    float left, top, width, height;
  };
  static Cover OfficerCover(Cover bridge, std::size_t count, float tile_width, float tile_height, float gap_x,
                            float gap_y)
  {
    if (!count)
      return bridge;
    const float width = static_cast<float>(count) * (tile_width + gap_x) - gap_x;
    return {bridge.left + (bridge.width - width) / 2, bridge.top - bridge.height - gap_y, width, tile_height};
  }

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

  // Controls can start disappearing just before the screen reports a transition.
  // Require two consecutive changed samples at the existing action-check cadence.
  bool ConfirmActionChange(bool changed)
  {
    const bool confirmed = changed && changing_;
    changing_            = changed && !confirmed;
    return confirmed;
  }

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
  bool                 changing_   = false;
  std::optional<float> previous_;
};
