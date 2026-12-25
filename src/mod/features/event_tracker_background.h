#pragma once

#include "features/event_tracker_style.h"

#include <algorithm>
#include <array>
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

// The frame and the moving rectangles share the same colors at the seam.
struct PhDPalette {
  std::array<uint32_t, 4> background;
  uint32_t                glow, edge, bar, panel, timer, accent, tab_edge, elapsed;
};

constexpr float BackgroundFactor(int32_t percent)
{ return std::clamp(percent, 0, 100) / 100.f; }

// Both PhD styles use Classic's dark trough at full panel opacity.
constexpr float PhDElapsedAlpha(int32_t percent)
{ return .96f * BackgroundFactor(percent); }

constexpr PhDPalette PhDColors(EventTrackerSkin skin)
{
  switch (skin) {
    case EventTrackerSkin::kGreen:
      return {{0x091612, 0x081312, 0x061013, 0x050e14},
              0x5a966f,
              0x93bc9f,
              0x467556,
              0x406c4f,
              0x7fb391,
              0xfe9804,
              0x10231a,
              0x13241e};
    case EventTrackerSkin::kPicard:
      return {{0x091612, 0x081312, 0x061013, 0x050e14},
              0x6d748c,
              0x9ea5ba,
              0x646b83,
              0x485068,
              0x9ea5ba,
              0xe7442a,
              0x111419,
              0x111419};
    case EventTrackerSkin::kMjHat:
      return {{0x1a0d26, 0x150d23, 0x110e20, 0x0b0a18},
              0xa16bcc,
              0xc7a1ff,
              0x783d9e,
              0x783d9e,
              0xc7a1ff,
              0xff963d,
              0x251733,
              0x251733};
    default:
      return {{0x081724, 0x081621, 0x07131e, 0x050e18},
              0x3d91bb,
              0x7ab5d4,
              0x286585,
              0x286585,
              0x91cae6,
              0xffbb54,
              0x102536,
              0x102536};
  }
}

// Guard each sprite with a copy of its outer texels. The one-column gradients stretch
// across a panel and must not pick up the adjacent glow through bilinear filtering.
inline constexpr int        kPhDArtWidth = kPhDBody + 8, kPhDArtHeight = kPhDGlow + 2;
inline constexpr int        kPhDBaseX = 1, kPhDGlowX = 4, kPhDEdgeX = kPhDArtWidth - 2;
inline std::vector<uint8_t> PhDPanelPixels(EventTrackerSkin skin, bool border)
{
  constexpr PhDStop    glow[]   = {{0, .34f},    {.15f, .285f}, {.32f, .20f}, {.50f, .115f},
                                   {.68f, .05f}, {.86f, .012f}, {1, 0}};
  constexpr PhDStop    edge[]   = {{0, .85f}, {.20f, .56f}, {.42f, .32f}, {.66f, .14f}, {.86f, .04f}, {1, 0}};
  constexpr PhDStop    base[]   = {{0, .92f}, {.35f, .86f}, {.7f, .75f}, {1, .66f}};
  const auto           palette  = PhDColors(skin);
  std::vector<uint8_t> pixels(kPhDArtWidth * kPhDArtHeight * 4);
  for (int y = 0; y < kPhDArtHeight; ++y) {
    auto*       row = pixels.data() + y * kPhDArtWidth * 4;
    const float t   = float(std::clamp(y - 1, 0, kPhDGlow - 1)) / (kPhDGlow - 1);
    const int   i   = t < base[1].at ? 0 : t < base[2].at ? 1 : 2;
    for (int offset = -1; offset <= 1; ++offset) {
      PhDPixel(row + (kPhDBaseX + offset) * 4, palette.background[i], palette.background[i + 1],
               (t - base[i].at) / (base[i + 1].at - base[i].at), PhDFade(t, base));
      if (border)
        PhDPixel(row + (kPhDEdgeX + offset) * 4, palette.edge, palette.edge, 0, PhDFade(t, edge));
    }
    for (int x = -1; x <= kPhDBody; ++x) {
      const float dx = (std::clamp(x, 0, kPhDBody - 1) + .5f - kPhDBody / 2.f) / (.72f * kPhDBody);
      PhDPixel(row + (x + kPhDGlowX) * 4, palette.glow, palette.glow, 0, PhDFade(std::sqrt(dx * dx + t * t), glow));
    }
  }
  return pixels;
}

// PhD keeps the elbow and end cap in one reusable sprite. The three rectangles
// between them can move with the clock without generating a texture per tick.
enum class PhDFoot { Thin, Filled, Classic };

inline std::vector<uint8_t> PhDFramePixels(EventTrackerSkin skin, PhDFoot foot = PhDFoot::Thin)
{
  const auto           palette = PhDColors(skin);
  const bool           filled  = foot == PhDFoot::Filled;
  const bool           classic = foot == PhDFoot::Classic;
  const float          radius  = classic ? 10.f : 8.f;
  const float          inner_x = (filled ? 62.f : 4.f) + radius;
  const int            run     = filled ? kPhDFilledRunStart : kPhDRunStart;
  std::vector<uint8_t> pixels(kPhDWidth * kPhDElbow * 4);
  for (int y = 0; y < kPhDElbow; ++y) {
    auto* row = pixels.data() + y * kPhDWidth * 4;
    // Classic has a broader turn into the same 18-unit bar. The filled foot ends at y=26.
    // Extend one texel beneath the moving bar to prevent a bilinear seam at fractional HUD scales.
    for (int x = 0; x <= run && (!filled || y < 26); ++x) {
      const float dx       = std::max(0.f, inner_x - x - .5f);
      const float dy       = std::max(0.f, 18.f + radius - y - .5f);
      const float coverage = y < 18 ? CardDepth(x, y, classic ? 18 : 8) : std::sqrt(dx * dx + dy * dy) - (radius - .5f);
      PhDPixel(row + 4 * x, palette.bar, palette.bar, 0, coverage);
    }
    if (y < 18)
      for (int x = 0; x < 9; ++x)
        PhDPixel(row + 4 * (kPhDWidth - 1 - x), palette.accent, palette.accent, 0,
                 CardDepth(x, std::min(y, 17 - y), 9));
  }
  return pixels;
}

// Share the same sampled edges for the bar and timer even at fractional HUD scales.
template <typename Color> std::vector<uint8_t> GreenBandPixels(bool rounded, Color cap, Color bar, Color timer)
{
  constexpr int        height = static_cast<int>(kCardClock), inset = kGreenBandInset;
  constexpr auto       stripe = ArrangeGroupTag(EventTrackerLabels::kStripe).edge;
  constexpr Color      orange{1, 0.6f, 0, 1};
  std::vector<uint8_t> pixels(kPanelPixels * height * 4);
  for (int y = inset; y < height - inset; ++y) {
    // Match the bottom inset at both ends, clear of the card outline.
    for (int x = inset; x < kPanelPixels - inset; ++x) {
      const int  edge  = std::min(x, kPanelPixels - 1 - x);
      const bool left  = x < stripe.x;
      const bool right = x >= kPanelPixels - kCardCap;
      const bool body  = x >= stripe.x + stripe.width && x < kGreenClockX - kBandGap;
      const bool clock = x >= kGreenClockX && x < kGreenClockX + kCardTabWidth;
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
