// The parts of InkEngine that need no stroke in progress: brushes, drawing data for stored
// strokes, and shape recognition. See ink_engine.cpp for the other files.

#include "engine/ink_engine.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ink_stroke_modeler/stroke_modeler.h>

#include "engine/brush/brush_presets.hpp"
#include "engine/brush/brush_serialization.hpp"
#include "engine/physics/ink_stroke_finisher.hpp"
#include "engine/post_processing/shape_recognizer.hpp"
#include "pipelines/vector/ink_generator.hpp"

namespace Folio {
namespace {

// The stroke as it looks long after the pen lifted: nothing left to drip, blink or wobble.
std::vector<CapsuleInstance> SettledBrushCapsules(std::span<const StrokePoint> points,
                                                  const Brush& brush,
                                                  const InkingConfig* tiltConfig) {
  std::vector<CapsuleInstance> capsules;
  if (points.empty()) return capsules;
  // Draw it as it would look an hour after it was finished
  const double ended = std::max(points.back().timestampSec, 1e-3);
  InkEngine::BuildBrushCapsules(points, brush, ended + 3600.0, capsules, ended, nullptr,
                                tiltConfig);
  // Parts that have faded away should not count toward bounds or outlines
  std::erase_if(capsules, [](const CapsuleInstance& c) {
    return (c.colorRgba >> 24) == 0 && (c.colorRgbaEnd >> 24) == 0;  // Fully transparent
  });
  return capsules;
}

// Adds one capsule to the path as a closed contour.
void AddCapsuleContour(InkPath& path, const CapsuleInstance& c) {
  constexpr double kPi = std::numbers::pi;
  const double ax = c.pointA.x, ay = c.pointA.y, bx = c.pointB.x, by = c.pointB.y;
  const double ra = c.radii.x, rb = c.radii.y;
  const double length = std::hypot(bx - ax, by - ay);

  // Every contour turns the same way, so overlapping pieces join instead of cancelling out
  bool started = false;
  // Adds part of a circle to the path, from one angle to another (radians)
  const auto arc = [&](double cx, double cy, double r, double from, double to) {
    // Points along the circle about 0.3 mm apart, 8 to 48 for a full turn
    const int full = std::clamp(static_cast<int>(2.0 * kPi * r / 0.3) + 8, 8, 48);
    const int steps = std::max(1, static_cast<int>(std::ceil(full * (to - from) / (2.0 * kPi))));
    for (int i = 0; i <= steps; ++i) {
      const double a = from + (to - from) * i / steps;
      const double x = cx + r * std::cos(a), y = cy + r * std::sin(a);
      if (started) {
        path.lineTo(x, y);
      } else {
        path.moveTo(x, y);
      }
      started = true;
    }
  };

  if (length <= std::abs(ra - rb) + 1e-6) {  // One end swallows the other: a circle
    const bool a = ra >= rb;
    if (std::max(ra, rb) <= 0.0) return;
    arc(a ? ax : bx, a ? ay : by, std::max(ra, rb), 0.0, 2.0 * kPi);
  } else {
    // Two circles joined by the lines that touch both
    const double along = std::atan2(by - ay, bx - ax);
    const double side = std::acos(std::clamp((ra - rb) / length, -1.0, 1.0));  // Tangent angle
    arc(bx, by, rb, along - side, along + side);
    arc(ax, ay, ra, along + side, along - side + 2.0 * kPi);
  }
  path.close();
}

}  // namespace

// True if the brush only paints the line itself: one round, unbroken coat at the line's own width,
// with nothing moving, offsetting or reshaping it. Its outline is then simply the line's edge.
bool InkEngine::IsPlainPen(const Brush& brush) noexcept {
  if (brush.coats.empty()) return true;
  if (brush.coats.size() != 1) return false;
  const BrushCoatSpec& c = brush.coats.front();
  return c.paintMethod == PaintMethod::Line && c.nib.shape == NibShape::Round &&
         c.modulators.empty() && c.widthScale == 1.0f && c.radiusEndRatio == 1.0f &&
         c.lateralOffsetMm == 0.0f && c.lateralOffsetRatio == 0.0f && c.worldOffsetX == 0.0f &&
         c.worldOffsetXRatio == 0.0f && c.worldOffsetY == 0.0f && c.worldOffsetYRatio == 0.0f &&
         c.startSkipBrushSizes == 0.0f && c.endSkipBrushSizes == 0.0f;
}

// Brushes: these hand on to the brush code, so a host only needs InkEngine
std::vector<Brush> InkEngine::GetBuiltInBrushPresets() { return BuiltInBrushes(); }

Brush InkEngine::GetBrushPreset(BrushPreset preset) { return BuiltInBrush(preset); }

std::string InkEngine::SaveBrush(const Brush& brush) { return SerializeBrush(brush); }

std::optional<Brush> InkEngine::LoadBrush(std::string_view text) { return ParseBrush(text); }

// What a stored stroke looks like at currentTimeSec; live effects move as that time goes on
void InkEngine::BuildBrushCapsules(std::span<const StrokePoint> points, const Brush& brush,
                                   double currentTimeSec,
                                   std::vector<CapsuleInstance>& outInstances,
                                   double strokeEndTimeSec, std::vector<uint32_t>* coatEnds,
                                   const InkingConfig* tiltConfig) {
  CapsuleBuilder::BuildBrushInstances(points, brush, currentTimeSec, outInstances, strokeEndTimeSec,
                                      coatEnds, tiltConfig);
}

// For erasing and selecting. See core/stroke_collision.hpp.
std::vector<Segment1D> InkEngine::BuildHitTestSegments(const std::vector<StrokePoint>& points) {
  return InkStrokeFinisher::BuildCollisionSegments(points);
}

// Builds the stroke's capsules to measure them, so keep the result instead of asking every frame.
BoundingBox2D InkEngine::ComputeBrushBounds(std::span<const StrokePoint> points, const Brush& brush,
                                            const InkingConfig* tiltConfig) {
  // A box around both round ends of every capsule
  BoundingBox2D box;
  bool first = true;
  for (const CapsuleInstance& c : SettledBrushCapsules(points, brush, tiltConfig)) {
    for (const auto& [p, r] : {std::pair{c.pointA, c.radii.x}, std::pair{c.pointB, c.radii.y}}) {
      const BoundingBox2D end(p.x - r, p.y - r, p.x + r, p.y + r);
      box = first ? end
                  : BoundingBox2D(std::min(box.x0, end.x0), std::min(box.y0, end.y0),
                                  std::max(box.x1, end.x1), std::max(box.y1, end.y1));
      first = false;
    }
  }
  return box;
}

// Two ways: the clean edge of the line where possible, else the outline of every capsule.
InkPath InkEngine::BuildBrushOutline(std::span<const StrokePoint> points, const Brush& brush,
                                     const InkingConfig* tiltConfig, CapType capType,
                                     bool isClosedShape) {
  const bool broken =
      brush.pattern != StrokePattern::Solid && brush.pattern != StrokePattern::Custom;
  // The clean edge, where the brush allows it: smaller and smoother
  if (broken || (IsPlainPen(brush) && !brush.emitsSnow)) {
    return InkGenerator::GenerateStroke({points.begin(), points.end()}, capType,
                                        broken ? brush.pattern : StrokePattern::Solid,
                                        isClosedShape);
  }
  InkPath path;
  // One closed contour per capsule, all in one path
  for (const CapsuleInstance& c : SettledBrushCapsules(points, brush, tiltConfig)) {
    AddCapsuleContour(path, c);
  }
  return path;
}

// Shape recognition with this engine's settings, or with settings you pass in
ShapeRecognitionResult InkEngine::RecognizeShape(const std::vector<StrokePoint>& points) const {
  return RecognizeShape(points, m_config);
}

ShapeRecognitionResult InkEngine::RecognizeShape(const std::vector<StrokePoint>& points,
                                                 const InkingConfig& config) {
  return ShapeRecognizer::ClassifyAndFit(points, config);
}

}  // namespace Folio
