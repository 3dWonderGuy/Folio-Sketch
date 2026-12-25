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

constexpr float kShortestShapeMm = 5.0f;  // A tap or a tiny mark held still is not a shape

// The angle, moved onto 0, 45, 90 degrees and so on if it is within toleranceRad of one.
double Straighten(double angleRad, double toleranceRad) {
  constexpr double kStep = std::numbers::pi / 4.0;
  const double nearest = std::round(angleRad / kStep) * kStep;
  return std::abs(angleRad - nearest) <= toleranceRad ? nearest : angleRad;
}

// A line keeps its start and puts its end at the pen.
ShapeDefinition StretchLine(const ShapeDefinition& line, Point2D pen, double toleranceRad) {
  const Point2D start{line.center.x - 0.5 * line.width * std::cos(line.rotationRad),
                      line.center.y - 0.5 * line.width * std::sin(line.rotationRad)};
  const double length = std::hypot(pen.x - start.x, pen.y - start.y);
  const double angle = Straighten(std::atan2(pen.y - start.y, pen.x - start.x), toleranceRad);
  return ShapeFromLine(start,
                       {start.x + length * std::cos(angle), start.y + length * std::sin(angle)});
}

// Any other shape grows and turns around its centre by as much as the pen has, going from `from`
// to `to`. False if the pen started too close to the centre to tell which way it turned.
bool ResizeAroundCenter(ShapeDefinition& shape, Point2D from, Point2D to, double toleranceRad) {
  const double ax = from.x - shape.center.x, ay = from.y - shape.center.y;
  const double bx = to.x - shape.center.x, by = to.y - shape.center.y;
  const double before = std::hypot(ax, ay);
  const double now = std::hypot(bx, by);
  if (before < 1.0) return false;

  const double scale = std::max(now / before, 0.05);
  ScaleShape(shape, scale, scale);
  if (now >= 1.0) {
    const double turned = std::atan2(ax * by - ay * bx, ax * bx + ay * by);
    shape.rotationRad = Straighten(shape.rotationRad + turned, toleranceRad);
  }
  return true;
}

}  // namespace

float InkEngine::UpdateHoldToSnap(double nowSec) {
  if (!IsHoldPending()) return 0.0f;

  // Measure the line, stopping as soon as it is long enough
  float length = 0.0f;
  for (size_t i = 1; i < m_liveModeledPoints.size() && length < kShortestShapeMm; ++i) {
    length +=
        static_cast<float>(std::hypot(m_liveModeledPoints[i].x - m_liveModeledPoints[i - 1].x,
                                      m_liveModeledPoints[i].y - m_liveModeledPoints[i - 1].y));
  }
  if (length < kShortestShapeMm) return 0.0f;

  // How far through the hold we are
  const double duration = std::max(0.05f, m_config.shapeSnapping.holdDwellDurationSec);
  const float progress =
      static_cast<float>(std::clamp((nowSec - m_holdSinceSec) / duration, 0.0, 1.0));
  if (progress >= 1.0f) {
    m_holdSpent = true;
    SnapStroke();
  }
  return progress;
}

ShapeRecognitionResult InkEngine::SnapStroke() {
  if (!m_isStrokeActive) return {};
  ShapeRecognitionResult result = RecognizeShape(m_liveModeledPoints);
  if (result.type != RecognizedShapeType::None) SnapToShape(result.shape);
  return result;
}

bool InkEngine::SnapToShape(const ShapeDefinition& shape) {
  if (!m_isStrokeActive || shape.kind == ShapeKind::None || m_liveModeledPoints.empty()) {
    return false;
  }

  // The outline takes the average width of the freehand ink
  float radius = m_snapRadius;
  if (!m_isSnapped) {
    radius = 0.0f;
    for (const StrokePoint& p : m_liveModeledPoints) radius += p.r;
    radius /= static_cast<float>(m_liveModeledPoints.size());
  }
  if (!ReplaceStroke(BuildShapeStroke(shape, radius))) return false;

  m_snapShape = m_snapBase = shape;
  m_snapRadius = radius;
  m_snapAnchor = m_activeStrokePoints.empty()
                     ? shape.center
                     : Point2D{m_activeStrokePoints.back().x, m_activeStrokePoints.back().y};
  m_snapOffset = {};
  m_snapAdjusting = false;
  return true;
}

bool InkEngine::ReplaceStroke(std::vector<StrokePoint> points) {
  if (!m_isStrokeActive || points.size() < 2) return false;
  // Keep the freehand stroke, but only the first time
  if (!m_isSnapped) m_freehandPoints = m_liveModeledPoints;
  m_snapShape = {};
  // Your points have no times of their own
  for (StrokePoint& p : points) p.timestampSec = m_lastPointTimeSec;
  m_liveModeledPoints.assign(points.begin(), points.end());
  m_isSnapped = true;
  HidePrediction();
  RebuildLiveCapsules();
  return true;
}

void InkEngine::AdjustSnappedShape(double worldX, double worldY) {
  if (m_snapShape.kind == ShapeKind::None) return;  // Replaced with raw points: nothing to reshape

  // Ignore the wobble of a resting or lifting pen
  if (!m_snapAdjusting) {
    const double moved = std::hypot(worldX - m_snapAnchor.x, worldY - m_snapAnchor.y) * m_zoomScale;
    if (moved <= m_config.shapeSnapping.movementThresholdMm) return;
    m_snapAdjusting = true;
  }

  const double toleranceRad = m_config.shapeSnapping.axisSnapAngleDeg * std::numbers::pi / 180.0;
  ShapeDefinition shape = m_snapBase;  // Always from the start, so errors don't pile up
  if (shape.kind == ShapeKind::Line) {
    shape = StretchLine(shape, {worldX, worldY}, toleranceRad);
  } else {
    const Point2D pen{worldX - m_snapOffset.x, worldY - m_snapOffset.y};
    if (!ResizeAroundCenter(shape, m_snapAnchor, pen, toleranceRad)) return;
  }
  TranslateShape(shape, m_snapOffset.x, m_snapOffset.y);
  m_snapShape = std::move(shape);
  RedrawSnappedShape();
}

void InkEngine::MoveSnappedShape(double dxMm, double dyMm) {
  if (!m_isSnapped || m_snapShape.kind == ShapeKind::None) return;
  m_snapOffset = {m_snapOffset.x + dxMm, m_snapOffset.y + dyMm};
  TranslateShape(m_snapShape, dxMm, dyMm);
  RedrawSnappedShape();
}

void InkEngine::RedrawSnappedShape() {
  const std::vector<StrokePoint> outline = BuildShapeStroke(m_snapShape, m_snapRadius);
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
