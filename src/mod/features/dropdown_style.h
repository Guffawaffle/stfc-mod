#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// The blue dropdown fixture. The face and tab use the same finish. Typography,
// the chevron, the toggle and the meaning of a check stay with their controls.
namespace dropdown_style
{
struct Shape {
  int width, height, radius;
};
inline constexpr Shape compact{140, 48, 5}, wide{224, 48, 5}, tab{60, 24, 4};
inline constexpr float top = 7, drop = 14;

struct Color {
  uint8_t r, g, b, a{255};
};
inline Color Blend(Color from, Color to, float amount)
{
  const float f       = std::clamp(amount, 0.f, 1.f);
  auto        channel = [f](float a, float b) { return uint8_t(a + (b - a) * f + .5f); };
  return {channel(from.r, to.r), channel(from.g, to.g), channel(from.b, to.b)};
}

// Unity expects the bottom row first. The center is constant along each row,
// so only the end caps need a distance calculation.
inline std::vector<uint8_t> Pixels(Shape shape)
{
  constexpr Color light{64, 148, 208}, dark{24, 79, 136}, edge{143, 218, 255};
  const auto [width, height, radius] = shape;
  std::vector<uint8_t> pixels(width * height * 4);
  for (int y = 0; y < height; ++y) {
    const auto  t     = float(y) / (height - 1);
    const auto  fill  = Blend(light, dark, t);
    const auto  rim   = Blend(edge, dark, .35f * t);
    const auto  gloss = .18f * std::max(0.f, 1.f - y / 6.f);
    const float dy    = std::max(0.f, radius - std::min(y, height - 1 - y) - .5f);
    auto        paint = [&](int x) {
      const float dx    = std::max(0.f, radius - x - .5f);
      const float depth = radius - std::sqrt(dx * dx + dy * dy);
      auto        color = Blend(Blend(rim, fill, depth - 1.25f), {255, 255, 255}, gloss);
      color.a           = uint8_t(255 * std::clamp(depth + .5f, 0.f, 1.f) + .5f);
      return color;
    };
    auto put = [&](int x, Color color) {
      auto* p = pixels.data() + 4 * ((height - 1 - y) * width + x);
      p[0]    = color.r;
      p[1]    = color.g;
      p[2]    = color.b;
      p[3]    = color.a;
    };
    for (int x = 0; x < radius; ++x) {
      const auto color = paint(x);
      put(x, color);
      put(width - 1 - x, color);
    }
    const auto center = paint(radius);
    for (int x = radius; x < width - radius; ++x)
      put(x, center);
  }
  return pixels;
}
} // namespace dropdown_style
