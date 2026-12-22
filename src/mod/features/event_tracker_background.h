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

// Sample the PhD card from the countdown up. One texture supplies three sprites:
// the stretched background, a bottom glow up to 84 units high and the fading right edge.
struct PhDStop {
  float at, value;
};

template <size_t N> constexpr float PhDFade(float t, const PhDStop (&stops)[N])
{
  for (size_t i = 1; i < N; ++i) {
    const auto a = stops[i - 1], b = stops[i];
    if (t <= b.at)
      return std::lerp(a.value, b.value, (t - a.at) / (b.at - a.at));
  }
  return stops[N - 1].value;
}

inline void PhDPixel(uint8_t* pixel, uint32_t from, uint32_t to, float t, float alpha = 1)
{
  for (int i = 0; i < 3; ++i) {
    const int bits = (2 - i) * 8;
    pixel[i]       = PixelByte(std::lerp(float((from >> bits) & 255), float((to >> bits) & 255), t) / 255);
  }
  pixel[3] = PixelByte(alpha);
}

// Guard each sprite with a copy of its outer texels. The one-column gradients stretch
// across a panel and must not pick up the adjacent glow through bilinear filtering.
inline constexpr int        kPhDArtWidth = kPhDBody + 8, kPhDArtHeight = kPhDGlow + 2;
inline constexpr int        kPhDBaseX = 1, kPhDGlowX = 4, kPhDEdgeX = kPhDArtWidth - 2;
inline std::vector<uint8_t> PhDPanelPixels(bool border)
{
  constexpr PhDStop    glow[]   = {{0, .34f},    {.15f, .285f}, {.32f, .20f}, {.50f, .115f},
                                   {.68f, .05f}, {.86f, .012f}, {1, 0}};
  constexpr PhDStop    edge[]   = {{0, .85f}, {.20f, .56f}, {.42f, .32f}, {.66f, .14f}, {.86f, .04f}, {1, 0}};
  constexpr PhDStop    base[]   = {{0, .92f}, {.35f, .86f}, {.7f, .75f}, {1, .66f}};
  constexpr uint32_t   colors[] = {0x091612, 0x081312, 0x061013, 0x050e14};
  std::vector<uint8_t> pixels(kPhDArtWidth * kPhDArtHeight * 4);
  for (int y = 0; y < kPhDArtHeight; ++y) {
    auto*       row = pixels.data() + y * kPhDArtWidth * 4;
    const float t   = float(std::clamp(y - 1, 0, kPhDGlow - 1)) / (kPhDGlow - 1);
    const int   i   = t < base[1].at ? 0 : t < base[2].at ? 1 : 2;
    for (int offset = -1; offset <= 1; ++offset) {
      PhDPixel(row + (kPhDBaseX + offset) * 4, colors[i], colors[i + 1],
               (t - base[i].at) / (base[i + 1].at - base[i].at), PhDFade(t, base));
      if (border)
        PhDPixel(row + (kPhDEdgeX + offset) * 4, 0x93bc9f, 0x93bc9f, 0, PhDFade(t, edge));
    }
    for (int x = -1; x <= kPhDBody; ++x) {
      const float dx = (std::clamp(x, 0, kPhDBody - 1) + .5f - kPhDBody / 2.f) / (.72f * kPhDBody);
      PhDPixel(row + (x + kPhDGlowX) * 4, 0x5a966f, 0x5a966f, 0, PhDFade(std::sqrt(dx * dx + t * t), glow));
    }
  }
  return pixels;
}

inline std::vector<uint8_t> PhDBandPixels(bool urgent)
{
  constexpr int        height = int(kCardClock), end = kPhDClockX - kPhDGap;
  std::vector<uint8_t> pixels(kPhDWidth * height * 4);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < kPhDWidth; ++x) {
      auto*     pixel = pixels.data() + (y * kPhDWidth + x) * 4;
      const int edge  = std::min(x, kPhDWidth - 1 - x);
      if (edge < kCardCap) {
        const auto cap = x < kCardCap ? 0x93bc9f : 0xff9900;
        PhDPixel(pixel, cap, cap, 0, CardDepth(edge, std::min(y, height - 1 - y), kCardCap));
      } else if (x >= kPhDInset && x < end) {
        const float dx = (2.f * x - end - kPhDInset) / (end - kPhDInset);
        const float dy = 1 - float(y) / (height - 1);
        PhDPixel(pixel, 0x528765, 0x467556, std::min(1.f, std::sqrt(dx * dx + dy * dy)));
      } else if (x >= kPhDClockX && x < kPhDClockX + kCardTabWidth) {
        const auto timer = urgent ? 0xffc266 : 0x93bc9f;
        PhDPixel(pixel, timer, timer, 0);
      }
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
