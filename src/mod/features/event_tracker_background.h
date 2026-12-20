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
inline float CardDepth(int32_t x, int32_t y)
{
  const float dx = std::max(0.f, kCardRadius - x - 0.5f);
  const float dy = std::max(0.f, kCardRadius - y - 0.5f);
  return kCardRadius + 0.5f - std::sqrt(dx * dx + dy * dy);
}

inline uint8_t PixelByte(float value)
{ return static_cast<uint8_t>(std::clamp(value, 0.f, 1.f) * 255 + 0.5f); }

// Bake the skin's full-strength color once. Unity applies the slider to this single
// image, so a partly transparent fill can never reveal an extra layer of frame color.
template <typename Color> std::vector<uint8_t> BackgroundPixels(Color fill, Color frame, bool cards, bool border)
{
  std::vector<uint8_t> pixels(kPanelPixels * kPanelSampleHeight * 4);
  for (int32_t y = 0; y < kPanelSampleHeight; ++y) {
    const auto bottom = std::min(y, kPanelSampleHeight - 1 - y);
    for (int32_t x = 0; x < kPanelPixels; ++x) {
      const auto  left  = std::min(x, kPanelPixels - 1 - x);
      const float depth = cards ? CardDepth(left, bottom) : 1.f + std::min(left, bottom);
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

// Unity texture rows start at the bottom. Only the bottom-left corner touches the panel's curve.
inline std::vector<uint8_t> TabPixels()
{
  std::vector<uint8_t> pixels(kCardTabWidth * static_cast<int32_t>(kCardClock) * 4, 255);
  for (int32_t y = 0; y < kCardRadius; ++y)
    for (int32_t x = 0; x < kCardRadius; ++x)
      pixels[(y * kCardTabWidth + x) * 4 + 3] = PixelByte(CardDepth(x, y));
  return pixels;
}
} // namespace event_tracker
