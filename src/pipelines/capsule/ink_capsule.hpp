#pragma once
/**
 * @file src/pipelines/capsule/ink_capsule.hpp
 * @brief The pieces that ink is drawn with on the GPU, and the functions that make them.
 *
 * A capsule is a short line with round ends, which may be thicker at one end than at the other.
 * A stroke is a row of them, each starting where the last one ended:
 *
 *   points of the stroke    o------o-----o--------o
 *   capsules                (======)(=====)(=======)
 *
 * The GPU draws each capsule from its 32 bytes, with smooth edges at any zoom, so there are no
 * triangles or images to make. A backend copies the whole list to the GPU as it is.
 */

#include <algorithm>
#include <cstdint>
#include <span>
#include <type_traits>
#include <vector>

#include "core/ink_config.hpp"
#include "core/ink_stroke_data.hpp"
#include "engine/brush/brush.hpp"

namespace Folio {

// A color as the GPU wants it: one byte each for red (lowest), green, blue and opacity, with the
// first three already multiplied by the opacity. `opacity`, 0 to 1, is applied on top of the
// color's own.
[[nodiscard]] constexpr uint32_t PackPremultipliedGpuColor(ColorRgba c,
                                                           float opacity = 1.0f) noexcept {
  const float alpha = (static_cast<float>(c.a) / 255.0f) * std::clamp(opacity, 0.0f, 1.0f);
  // + 0.5 rounds to the nearest whole number
  const uint32_t r = static_cast<uint32_t>(static_cast<float>(c.r) * alpha + 0.5f);
  const uint32_t g = static_cast<uint32_t>(static_cast<float>(c.g) * alpha + 0.5f);
  const uint32_t b = static_cast<uint32_t>(static_cast<float>(c.b) * alpha + 0.5f);
  const uint32_t a = static_cast<uint32_t>(alpha * 255.0f + 0.5f);
  return (a << 24) | (b << 16) | (g << 8) | r;
}

// Two small numbers for the GPU, which works in float, not double. Used for places, directions and
// pairs of radii.
struct CapsuleVec2 {
  float x = 0.0f;
  float y = 0.0f;
};

// One capsule. The shaders read this layout byte for byte, so don't change it on its own.
struct CapsuleInstance {
  CapsuleVec2 pointA{};                 // Start, mm
  CapsuleVec2 pointB{};                 // End, mm
  CapsuleVec2 radii{};                  // Half the thickness at the start (x) and the end (y), mm
  uint32_t colorRgba = 0xFF000000u;     // At the start, from PackPremultipliedGpuColor
  uint32_t colorRgbaEnd = 0xFF000000u;  // At the end; it blends from one to the other
};
static_assert(sizeof(CapsuleInstance) == 32, "The shaders expect 32 bytes");
static_assert(std::is_trivially_copyable_v<CapsuleInstance>, "It is copied to the GPU as bytes");

// Applications reach these through InkEngine: LiveCapsuleSpan while drawing, BuildBrushCapsules
// for stored strokes. Each function replaces what is in outInstances.
class CapsuleBuilder {
 public:
  // A solid line. While drawing, pass the first segment that changed as fromSegment, with the
  // capsules from last time still in outInstances: only those from there on are made again.
  static void BuildCapsuleInstances(std::span<const StrokePoint> points, uint32_t colorRgba,
                                    std::vector<CapsuleInstance>& outInstances,
                                    size_t fromSegment = 0);

  // A dashed, dotted or dash-dot line; any other pattern is drawn solid. nominalRadiusMm sets the
  // length of dashes and gaps. Pass half the pen's width while drawing, so that dashes do not
  // shift as the stroke grows; 0 uses the average thickness of the stroke.
  static void BuildPatternedCapsules(std::span<const StrokePoint> points, uint32_t colorRgba,
                                     StrokePattern pattern,
                                     std::vector<CapsuleInstance>& outInstances,
                                     double nominalRadiusMm = 0.0);

  // A stroke drawn with its brush. See InkEngine::BuildBrushCapsules.
  static void BuildBrushInstances(std::span<const StrokePoint> points, const Brush& brush,
                                  double currentTimeSec, std::vector<CapsuleInstance>& outInstances,
                                  double strokeEndTimeSec = 0.0,
                                  std::vector<uint32_t>* coatEnds = nullptr,
                                  const InkingConfig* tiltConfig = nullptr);
};

}  // namespace Folio
