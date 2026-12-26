// Turning the stroke into a shape while the pen is still down, and reshaping it.
//
// Part of InkEngine; see ink_engine.cpp for the other files.

#include "engine/ink_engine.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

#include <ink_stroke_modeler/stroke_modeler.h>

namespace Folio {
namespace {

// The angle, moved onto 0, 45, 90 degrees and so on if it is within toleranceRad of one.
double Straighten(double angleRad, double toleranceRad) {
  // 45 degrees
  constexpr double kStep = std::numbers::pi / 4.0;
  const double nearest = std::round(angleRad / kStep) * kStep;
  return std::abs(angleRad - nearest) <= toleranceRad ? nearest : angleRad;
}

// A line keeps its start and puts its end at the pen.
ShapeDefinition StretchLine(const ShapeDefinition& line, Point2D pen, double toleranceRad) {
  // A line is stored as center, length and angle, so work its start point back out
  const Point2D start{line.center.x - 0.5 * line.width * std::cos(line.rotationRad),
                      line.center.y - 0.5 * line.width * std::sin(line.rotationRad)};
  // From the start to the pen
  const double length = std::hypot(pen.x - start.x, pen.y - start.y);
  const double angle = Straighten(std::atan2(pen.y - start.y, pen.x - start.x), toleranceRad);
  return ShapeFromLine(start,
                       {start.x + length * std::cos(angle), start.y + length * std::sin(angle)});
}

// Any other shape grows and turns around its center by as much as the pen has, going from `from`
// to `to`. False if the pen started too close to the center to tell which way it turned.
bool ResizeAroundCenter(ShapeDefinition& shape, Point2D from, Point2D to, double toleranceRad) {
  // a and b: from the center to where the pen was, and to where it is
  const double ax = from.x - shape.center.x, ay = from.y - shape.center.y;
  const double bx = to.x - shape.center.x, by = to.y - shape.center.y;
  const double before = std::hypot(ax, ay);
  const double now = std::hypot(bx, by);
  if (before < 1.0) return false;

  // Twice as far from the center makes the shape twice as big; it can't shrink to nothing
  const double scale = std::max(now / before, 0.05);
  ScaleShape(shape, scale, scale);
  if (now >= 1.0) {
    // The signed angle from a to b
    const double turned = std::atan2(ax * by - ay * bx, ax * bx + ay * by);
    shape.rotationRad = Straighten(shape.rotationRad + turned, toleranceRad);
  }
  return true;
}

}  // namespace

// The automatic way: snaps once the pen has been still for holdDwellDurationSec.
float InkEngine::UpdateHoldToSnap(double nowSec) {
  // Called by the host every frame. Returns 0 to 1: how far the hold has got, for a progress ring.
  if (!IsHoldPending()) return 0.0f;

  // Measure the line, stopping as soon as it is long enough
  const float minLength = m_config.shapeSnapping.minShapeLengthMm;
  float length = 0.0f;
  for (size_t i = 1; i < m_liveModeledPoints.size() && length < minLength; ++i) {
    length +=
        static_cast<float>(std::hypot(m_liveModeledPoints[i].x - m_liveModeledPoints[i - 1].x,
                                      m_liveModeledPoints[i].y - m_liveModeledPoints[i - 1].y));
  }
  if (length < minLength) return 0.0f;

  // How far through the hold we are
  const double duration = std::max(0.05f, m_config.shapeSnapping.holdDwellDurationSec);
  const float progress =
      static_cast<float>(std::clamp((nowSec - m_holdSinceSec) / duration, 0.0, 1.0));
  // Held long enough. Try once; the pen must move before another try.
  if (progress >= 1.0f) {
    m_holdSpent = true;
    SnapStroke();
  }
  return progress;
}

// The manual way: tries to snap now.
ShapeRecognitionResult InkEngine::SnapStroke() {
  // Ask the recognizer what the line looks like, and snap only if it is sure of a shape
  if (!m_isStrokeActive) return {};
  ShapeRecognitionResult result = RecognizeShape(m_liveModeledPoints);
  if (result.type != RecognizedShapeType::None) SnapToShape(result.shape);
  return result;
}

// Swaps the drawing for the shape's outline, and remembers where the pen was, to reshape it from
// there.
bool InkEngine::SnapToShape(const ShapeDefinition& shape) {
  if (!m_isStrokeActive || shape.kind == ShapeKind::None || m_liveModeledPoints.empty()) {
    return false;
  }

  // The outline takes the average width of the freehand ink
  // Swapping one snapped shape for another keeps the radius already worked out
  float radius = m_snapRadius;
  if (m_snapShape.kind == ShapeKind::None) {
    radius = 0.0f;
    for (const StrokePoint& p : m_liveModeledPoints) radius += p.r;
    radius /= static_cast<float>(m_liveModeledPoints.size());
  }
  if (!ReplaceStroke(BuildShapeStroke(shape, radius, kDefaultOutlineToleranceMm))) return false;

  // m_snapShape changes while dragging; m_snapBase stays as it was snapped. The anchor is where
  // the pen was at that moment, and the offset is how far the shape has been moved since.
  m_snapShape = m_snapBase = shape;
  m_snapRadius = radius;
  m_snapAnchor = m_activeStrokePoints.empty()
                     ? shape.center
                     : Point2D{m_activeStrokePoints.back().x, m_activeStrokePoints.back().y};
  m_snapOffset = {};
  m_snapAdjusting = false;
  return true;
}

// Swaps the points. The pen no longer draws after this.
bool InkEngine::ReplaceStroke(std::vector<StrokePoint> points) {
  if (!m_isStrokeActive || points.size() < 2) return false;
  // The first swap saves the freehand stroke, if the finished stroke is to hand it back
  if (!m_isSnapped && m_config.postProcessing.keepRawPoints) {
    m_freehandPoints = m_liveModeledPoints;
  }
  m_snapShape = {};
  // Your points have no times of their own
  for (StrokePoint& p : points) p.timestampSec = m_lastPointTimeSec;
  m_liveModeledPoints.assign(points.begin(), points.end());
  m_isSnapped = true;
  HidePrediction();
  RebuildLiveCapsules();
  return true;
}

// Called instead of drawing when the pen moves after a snap: resizes and turns the shape.
void InkEngine::AdjustSnappedShape(double worldX, double worldY) {
  if (m_snapShape.kind == ShapeKind::None) return;  // Replaced with raw points: nothing to reshape
  if (!m_config.shapeSnapping.resizeAfterSnap) return;

  // Ignore the wobble of a resting or lifting pen
  if (!m_snapAdjusting) {
    const double moved = std::hypot(worldX - m_snapAnchor.x, worldY - m_snapAnchor.y) * m_zoomScale;
    if (moved <= m_config.shapeSnapping.movementThresholdMm) return;
    m_snapAdjusting = true;
  }

  // How close to a straight or 45 degree angle counts as meant
  const double toleranceRad = m_config.shapeSnapping.axisSnapAngleDeg * std::numbers::pi / 180.0;
  ShapeDefinition shape = m_snapBase;  // Always from the start, so errors don't pile up
  // m_snapBase is where the shape was before any move, so take the move off the pen as well
  const Point2D pen{worldX - m_snapOffset.x, worldY - m_snapOffset.y};
  if (shape.kind == ShapeKind::Line) {
    shape = StretchLine(shape, pen, toleranceRad);
  } else if (!ResizeAroundCenter(shape, m_snapAnchor, pen, toleranceRad)) {
    return;
  }
  // Put back any move made with MoveSnappedShape
  TranslateShape(shape, m_snapOffset.x, m_snapOffset.y);
  m_snapShape = std::move(shape);
  RedrawSnappedShape();
}

// Slides the whole shape, keeping its size and angle. Distances are in world mm.
void InkEngine::MoveSnappedShape(double dxMm, double dyMm) {
  if (!m_isSnapped || m_snapShape.kind == ShapeKind::None) return;
  m_snapOffset = {m_snapOffset.x + dxMm, m_snapOffset.y + dyMm};
  TranslateShape(m_snapShape, dxMm, dyMm);
  RedrawSnappedShape();
}

// Rebuilds the outline after the shape changed
void InkEngine::RedrawSnappedShape() {
  const std::vector<StrokePoint> outline =
      BuildShapeStroke(m_snapShape, m_snapRadius, kDefaultOutlineToleranceMm);
  m_liveModeledPoints.assign(outline.begin(), outline.end());
  for (StrokePoint& p : m_liveModeledPoints) p.timestampSec = m_lastPointTimeSec;
  RebuildLiveCapsules();
}

// For when the whole line has changed, not just grown.
void InkEngine::RebuildLiveCapsules() noexcept {
  m_liveCapsules.clear();
  m_validLiveSegments = 0;
  m_capsulesDirty = true;
}

}  // namespace Folio
