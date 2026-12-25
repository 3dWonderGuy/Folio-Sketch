// What to draw while the pen is down: the ink so far, and the predicted tail ahead of the pen.
//
// Nothing here is built until the host asks for it. Part of InkEngine; see ink_engine.cpp for the
// other files.

#include "engine/ink_engine.hpp"

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

#include <ink_stroke_modeler/stroke_modeler.h>

#include "engine/physics/ink_physics_bridge.hpp"

namespace Folio {
namespace {

// Narrows the predicted tail toward a point. The narrowing is measured over distance and limited,
// so that the tip's circle never sits inside the stroke's round end: the sides of the tail then
// start at the stroke's outer edges instead of poking out from within it.
void TaperTail(std::vector<StrokePoint>& points, float tipTaperRatio) {
  const auto step = [&points](size_t i) {
    return static_cast<float>(
        std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y));
  };
  float tailLength = 0.0f;
  // The tail is measured first, then each point is narrowed by how far along it is
  for (size_t i = 1; i < points.size(); ++i) tailLength += step(i);
  if (tailLength <= 1e-4f) return;

  constexpr float kMaxTaperSlope = 0.5f;  // Radius lost per mm of tail
  const float baseR = points.front().r;
  const float minRatio = std::clamp(tipTaperRatio, 0.0f, 1.0f);
  const float tipR = std::max(baseR * minRatio, baseR - kMaxTaperSlope * tailLength);

  float travelled = 0.0f;
  for (size_t i = 1; i < points.size(); ++i) {
    travelled += step(i);
    points[i].r = baseR + (tipR - baseR) * (travelled / tailLength);
  }
}

// Makes the tail more transparent the further it is from the pen, where the guess is less sure.
void FadeTail(std::vector<CapsuleInstance>& capsules, ColorRgba color, float fadeStartMm,
              float endAlpha) {
  const auto length = [](const CapsuleInstance& c) {
    return std::hypot(c.pointB.x - c.pointA.x, c.pointB.y - c.pointA.y);
  };
  float total = 0.0f;
  for (const CapsuleInstance& c : capsules) total += length(c);

  const float fadeStart = std::max(0.0f, fadeStartMm);
  if (total <= fadeStart) return;

  float travelled = 0.0f;
  for (CapsuleInstance& c : capsules) {
    const float segment = length(c);
    // Each capsule gets the fade that belongs to its middle
    const float middle = travelled + 0.5f * segment;
    travelled += segment;
    if (middle <= fadeStart) continue;

    const float t = std::clamp((middle - fadeStart) / (total - fadeStart), 0.0f, 1.0f);
    c.colorRgba = PackPremultipliedGpuColor(color, std::lerp(1.0f, endAlpha, t));
    c.colorRgbaEnd = c.colorRgba;
  }
}

}  // namespace

std::span<const CapsuleInstance> InkEngine::LiveCapsuleSpan() const noexcept {
  SyncLiveCapsules();
  return m_liveCapsules;
}

std::span<const CapsuleInstance> InkEngine::PredictedCapsuleSpan() const noexcept {
  BuildPredictedCapsules();
  return m_predictedCapsules;
}

const std::vector<StrokePoint>& InkEngine::GetPredictedPoints() const noexcept {
  ComputePredictedPoints();
  return m_predictedPointsBuffer;
}

void InkEngine::SyncLiveCapsules() const {
  if (!m_capsulesDirty) return;
  m_capsulesDirty = false;

  // Nothing drawn yet
  if (m_liveModeledPoints.empty()) {
    m_liveCapsules.clear();
    m_validLiveSegments = 0;
    return;
  }

  const uint32_t color = PackPremultipliedGpuColor(m_activeBrush.color);
  if (m_liveModeledPoints.size() == 1) {  // A dot
    CapsuleBuilder::BuildCapsuleInstances(m_liveModeledPoints, color, m_liveCapsules);
    m_validLiveSegments = 0;
  } else if (m_activeBrush.pattern != StrokePattern::Solid) {
    // Dashes and dots are rebuilt whole: their number does not follow the number of points
    CapsuleBuilder::BuildPatternedCapsules(m_liveModeledPoints, color, m_activeBrush.pattern,
                                           m_liveCapsules, 0.5 * m_activeBrush.widthMm);
    m_validLiveSegments = 0;
  } else {
    // Only the new end is built, so a long stroke costs no more per pen sample than a short one
    CapsuleBuilder::BuildCapsuleInstances(m_liveModeledPoints, color, m_liveCapsules,
                                          m_validLiveSegments);
    m_validLiveSegments = m_liveCapsules.size();
  }
}

// A guess goes wrong where the line turns: it would stick out past the corner like a whisker.
bool InkEngine::IsTurningSharply() const noexcept {
  const auto& prediction = m_config.prediction;
  if (m_currentTurnAngleRad > prediction.turnSuppressionThresholdRad) return true;
  if (m_liveModeledPoints.size() < 3) return false;

  // The corner made by the last three points
  const StrokePoint& a = m_liveModeledPoints[m_liveModeledPoints.size() - 3];
  const StrokePoint& b = m_liveModeledPoints[m_liveModeledPoints.size() - 2];
  const StrokePoint& c = m_liveModeledPoints.back();
  const float abX = b.x - a.x, abY = b.y - a.y;
  const float bcX = c.x - b.x, bcY = c.y - b.y;
  const float ab = std::hypot(abX, abY);
  const float bc = std::hypot(bcX, bcY);
  if (ab <= 1e-4f || bc <= 1e-4f) return false;
  return (abX * bcX + abY * bcY) / (ab * bc) < prediction.maxCurvatureCosTheta;
}

void InkEngine::ComputePredictedPoints() const {
  if (!m_predictionDirty) return;
  m_predictionDirty = false;
  m_predictedPointsBuffer.clear();

  const auto& prediction = m_config.prediction;
  if (!prediction.enable || m_liveModeledPoints.empty()) return;
  // Guess nothing for a slow pen: there is little lag to hide, and the guess would jitter
  if (prediction.minSpeedMmPerSec > 0.0f && m_modeledSpeedMmPerSec < prediction.minSpeedMmPerSec) {
    return;
  }
  if (prediction.suppressOnTurns && IsTurningSharply()) return;
  // Ask the modeler where the line is heading
  if (!m_physicsBridge->Predict(m_predictionResultsBuffer)) return;

  // The tail starts at the newest point of the ink
  m_predictedPointsBuffer.reserve(m_predictionResultsBuffer.size() + 1);
  m_predictedPointsBuffer.push_back(m_liveModeledPoints.back());

  // The tail may not run further ahead of the pen than the pen itself would travel in the
  // lookahead time. The slower of model and raw speed is used, so a braking pen cuts it short.
  double headingX = 0.0, headingY = 0.0, reachMm = 0.0;
  const StylusInputPoint* pen = nullptr;
  // Which way the pen is going, from its last two samples. 0.3 mm of extra reach is allowed.
  if (m_activeStrokePoints.size() >= 2) {
    pen = &m_activeStrokePoints.back();
    const StylusInputPoint& before = m_activeStrokePoints[m_activeStrokePoints.size() - 2];
    headingX = pen->x - before.x;
    headingY = pen->y - before.y;
    const double step = std::hypot(headingX, headingY);
    const double dt = pen->timestampSec - before.timestampSec;
    const double speed =
        dt > 1e-4 ? std::min<double>(step / dt, m_modeledSpeedMmPerSec) : m_modeledSpeedMmPerSec;
    reachMm = speed * prediction.durationMs * 0.001 + 0.3;
  }

  // The tail keeps the width of the ink's last point, so that its edges carry on from the stroke's
  const float tipRadius = m_liveModeledPoints.back().r;
  for (const auto& res : m_predictionResultsBuffer) {
    StrokePoint pt = ToStrokePoint(res);
    if (pen) {
      // Points still catching up, behind the pen, are always kept
      const double aheadX = pt.x - pen->x, aheadY = pt.y - pen->y;
      const bool ahead = aheadX * headingX + aheadY * headingY > 0.0;
      if (ahead && std::hypot(aheadX, aheadY) > reachMm) break;
    }
    pt.r = tipRadius;
    m_predictedPointsBuffer.push_back(pt);
  }

  // Finish the tail with a point
  if (prediction.taperTip && m_predictedPointsBuffer.size() >= 2) {
    TaperTail(m_predictedPointsBuffer, prediction.tipTaperRatio);
  }
}

void InkEngine::BuildPredictedCapsules() const {
  if (!m_predictedCapsulesDirty) return;
  m_predictedCapsulesDirty = false;
  m_predictedCapsules.clear();

  ComputePredictedPoints();  // The capsules are made from the points

  // A solid tail would draw over the gaps of a patterned line
  if (m_predictedPointsBuffer.size() < 2 || m_activeBrush.pattern != StrokePattern::Solid) return;

  CapsuleBuilder::BuildCapsuleInstances(
      m_predictedPointsBuffer, PackPremultipliedGpuColor(m_activeBrush.color), m_predictedCapsules);
  if (m_config.prediction.fadeEnable) {
    FadeTail(m_predictedCapsules, m_activeBrush.color, m_config.prediction.fadeStartMm,
             m_config.prediction.fadeEndAlpha);
  }
}

}  // namespace Folio
