#pragma once

#include "features/event_tracker_style.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace event_tracker
{
// Measure from the nearest corner at pixel centers. The outermost pixel has coverage
// between zero and one, and the next pixel provides the inner edge of the outline.
inline float CardDepth(int32_t x, int32_t y, float radius = kCardRadius)
{
  const float dx = std::max(0.f, radius - x - 0.5f);
  const float dy = std::max(0.f, radius - y - 0.5f);
  return radius + 0.5f - std::sqrt(dx * dx + dy * dy);
}

inline uint8_t PixelByte(float value)
{ return static_cast<uint8_t>(std::clamp(value, 0.f, 1.f) * 255 + 0.5f); }

// Bake the skin's full-strength color once. Unity applies the slider to this single
// image, so a partly transparent fill can never reveal an extra layer of frame color.
template <typename Color> std::vector<uint8_t> BackgroundPixels(Color fill, Color frame, bool rounded, bool border)
{
  std::vector<uint8_t> pixels(kPanelPixels * kPanelSampleHeight * 4);
  for (int32_t y = 0; y < kPanelSampleHeight; ++y) {
    const auto bottom = std::min(y, kPanelSampleHeight - 1 - y);
    for (int32_t x = 0; x < kPanelPixels; ++x) {
      const auto  left  = std::min(x, kPanelPixels - 1 - x);
      const float depth = rounded ? CardDepth(left, bottom) : 1.f + std::min(left, bottom);
      const float front = fill.a * (border ? std::clamp(depth - 1, 0.f, 1.f) : 1.f);
      const float back  = frame.a * (1 - front);
      const float alpha = front + back;
      if (alpha == 0)
        continue;
      const auto mix = [=](float f, float b) { return PixelByte((f * front + b * back) / alpha); };
      const auto i   = (y * kPanelPixels + x) * 4;
      pixels[i]      = mix(fill.r, frame.r);
      pixels[i + 1]  = mix(fill.g, frame.g);
      pixels[i + 2]  = mix(fill.b, frame.b);
      pixels[i + 3]  = PixelByte(alpha * std::clamp(depth, 0.f, 1.f));
    }
  }
  return pixels;
}

// Share the same sampled edges for the bar and timer even at fractional HUD scales.
template <typename Color> std::vector<uint8_t> PhDBandPixels(bool rounded, Color cap, Color bar, Color timer)
{
  constexpr int        height = static_cast<int>(kCardClock), inset = kPhDBandInset;
  constexpr auto       stripe = ArrangeGroupTag(EventTrackerLabels::kStripe).edge;
  constexpr Color      orange{1, 0.6f, 0, 1};
  std::vector<uint8_t> pixels(kPanelPixels * height * 4);
  for (int y = inset; y < height - inset; ++y) {
    // Match the bottom inset at both ends, clear of the card outline.
    for (int x = inset; x < kPanelPixels - inset; ++x) {
      const int  edge  = std::min(x, kPanelPixels - 1 - x);
      const bool left  = x < stripe.x;
      const bool right = x >= kPanelPixels - kCardCap;
      const bool body  = x >= stripe.x + stripe.width && x < kPhDClockX - kBandGap;
      const bool clock = x >= kPhDClockX && x < kPhDClockX + kCardTabWidth;
      if (!left && !right && !body && !clock)
        continue;
      const auto rgb = left ? cap : right ? orange : clock ? timer : bar;
      const int  i   = (y * kPanelPixels + x) * 4;
      pixels[i]      = PixelByte(rgb.r);
      pixels[i + 1]  = PixelByte(rgb.g);
      pixels[i + 2]  = PixelByte(rgb.b);
      pixels[i + 3] =
          rounded && (left || right)
              ? PixelByte(CardDepth(edge - inset, std::min(y, height - 1 - y) - inset, kTimerFontSize / 2.f))
              : 255;
    }
  }
  return pixels;
}

// Both caps and the timer share one tint, including the change to the urgent color.
// Leave a clear span for the darker band. Unity texture rows start at the bottom.
inline std::vector<uint8_t> TabPixels(EventTrackerStrip strip, bool rounded)
{
  const bool           band   = strip == EventTrackerStrip::kBand;
  const int32_t        width  = TabWidth(strip);
  constexpr int32_t    height = static_cast<int32_t>(kCardClock);
  std::vector<uint8_t> pixels(width * height * 4, 255);
  for (int32_t y = 0; y < height; ++y) {
    for (int32_t x = 0; x < width; ++x) {
      auto&         alpha = pixels[(y * width + x) * 4 + 3];
      const int32_t edge  = band ? std::min(x, width - 1 - x) : x;
      if (band && edge >= kCardCap && (x < kBandInset || x >= kBandInset + kCardTabWidth))
        alpha = 0;
      else if (rounded && edge < kCardRadius)
        alpha = PixelByte(CardDepth(edge, band ? std::min(y, height - 1 - y) : y));
    }
  }
  return pixels;
}
} // namespace event_tracker
