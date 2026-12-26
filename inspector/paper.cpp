#include "inspector/paper.hpp"

#include <algorithm>
#include <cmath>

namespace Inspector {
namespace {

float Fract(float v) { return v - std::floor(v); }

// A random number from 0 to 1 for each cell. `count` cells later it is the same again.
float Random(int x, int y, int count) {
  const float a = static_cast<float>(x % count) * 0.1031f;
  const float b = static_cast<float>(y % count) * 0.1031f;
  float p = Fract(a), q = Fract(b), r = Fract(a);
  const float mixed = p * (q + 33.33f) + q * (r + 33.33f) + r * (p + 33.33f);
  p += mixed;
  q += mixed;
  r += mixed;
  return Fract((p + q) * r);
}

// Smooth hills between those numbers. `x` and `y` are in cells.
float Hills(float x, float y, int count) {
  const int left = static_cast<int>(x), top = static_cast<int>(y);
  const auto soft = [](float t) { return t * t * (3.0f - 2.0f * t); };
  const float u = soft(Fract(x)), v = soft(Fract(y));
  return std::lerp(std::lerp(Random(left, top, count), Random(left + 1, top, count), u),
                   std::lerp(Random(left, top + 1, count), Random(left + 1, top + 1, count), u), v);
}

}  // namespace

std::vector<uint8_t> MakePaper() {
  std::vector<uint8_t> pixels;
  pixels.reserve(static_cast<size_t>(kPaperPixels) * kPaperPixels * 4);
  // How many cells of each size fit in the picture. Whole numbers, so that its edges match.
  constexpr int kLarge = 44, kSmall = 124, kDust = 260;
  for (int row = 0; row < kPaperPixels; ++row) {
    for (int column = 0; column < kPaperPixels; ++column) {
      const float x = static_cast<float>(column) / kPaperPixels;
      const float y = static_cast<float>(row) / kPaperPixels;
      const float height =
          0.45f * Hills(x * kLarge, y * kLarge, kLarge) +
          0.35f * Hills(x * kSmall, y * kSmall, kSmall) +
          0.20f * Random(static_cast<int>(x * kDust), static_cast<int>(y * kDust), kDust);
      // Only the hills touch the pencil
      const float t = std::clamp((height - 0.31f) / 0.46f, 0.0f, 1.0f);
      const float touches = t * t * (3.0f - 2.0f * t);
      pixels.insert(pixels.end(),
                    {255, 255, 255, static_cast<uint8_t>((1.0f - touches) * 255.0f + 0.5f)});
    }
  }
  return pixels;
}

}  // namespace Inspector
