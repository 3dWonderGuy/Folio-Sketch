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
void TaperTail(std::vector<StrokePoint>& points, float tipTaperRatio, float maxSlope) {
  // Length of the step that ends at point i, in mm
  const auto step = [&points](size_t i) {
    return static_cast<float>(
        std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y));
  };
  float tailLength = 0.0f;
  // The tail is measured first, then each point is narrowed by how far along it is
  for (size_t i = 1; i < points.size(); ++i) tailLength += step(i);
  if (tailLength <= 1e-4f) return;

  // The start keeps its radius; the tip shrinks toward tipTaperRatio of it, but a short tail
  // is not allowed to shrink that sharply
  const float baseR = points.front().r;
  const float minRatio = std::clamp(tipTaperRatio, 0.0f, 1.0f);
  const float tipR = std::max(baseR * minRatio, baseR - std::max(0.0f, maxSlope) * tailLength);

  // Each point's radius follows how far along the tail it is
  float travelled = 0.0f;
  for (size_t i = 1; i < points.size(); ++i) {
    travelled += step(i);
    points[i].r = baseR + (tipR - baseR) * (travelled / tailLength);
  }
}

// Makes the tail more transparent the further it is from the pen, where the guess is less sure.
void FadeTail(std::vector<CapsuleInstance>& capsules, ColorRgba color, float fadeStartMm,
              float endAlpha) {
  // Length of one capsule, and of the whole tail
  const auto length = [](const CapsuleInstance& c) {
    return std::hypot(c.pointB.x - c.pointA.x, c.pointB.y - c.pointA.y);
  };
  float total = 0.0f;
  for (const CapsuleInstance& c : capsules) total += length(c);

  const float fadeStart = std::max(0.0f, fadeStartMm);
  // A tail shorter than the fade distance stays solid
  if (total <= fadeStart) return;

  float travelled = 0.0f;
  for (CapsuleInstance& c : capsules) {
    const float segment = length(c);
    // Each capsule gets the fade that belongs to its middle
    const float middle = travelled + 0.5f * segment;
    travelled += segment;
    if (middle <= fadeStart) continue;

    // t runs from 0 where fading begins to 1 at the tip, where the alpha is endAlpha
    const float t = std::clamp((middle - fadeStart) / (total - fadeStart), 0.0f, 1.0f);
    c.colorRgba = PackPremultipliedGpuColor(color, std::lerp(1.0f, endAlpha, t));
    c.colorRgbaEnd = c.colorRgba;
  }
}

}  // namespace

// The getters build on demand. They are const for the caller; the cached lists are mutable.
//
// The ink so far. Costs almost nothing if nothing changed since the last call.
std::span<const CapsuleInstance> InkEngine::LiveCapsuleSpan(double nowSec) const noexcept {
  // An animated brush changes as time passes, even when no sample arrives
  if (m_activeBrush.isAnimated || m_activeBrush.settlingDurationSec > 0.0f) {
    const double time = nowSec > 0.0 ? nowSec : m_lastPointTimeSec;
    if (time != m_liveBuildTimeSec) {
      m_liveBuildTimeSec = time;
      m_capsulesDirty = true;
    }
  }
  SyncLiveCapsules();
  return m_liveCapsules;
}

// The guessed tail. Empty for a brush with effects, which has it in the live capsules.
std::span<const CapsuleInstance> InkEngine::PredictedCapsuleSpan() const noexcept {
  BuildPredictedCapsules();
  return m_predictedCapsules;
}

// Built together with the live capsules, so bring those up to date first.
std::span<const uint32_t> InkEngine::LiveCoatEnds() const noexcept {
  SyncLiveCapsules();
  return m_liveCoatEnds;
}

// Decides between the cheap way (a plain line that only grows) and rebuilding the whole stroke.
bool InkEngine::HasLiveEffects() const noexcept {
  // Dashes and dots are drawn plain, as is a brush with no coats
  const Brush& brush = m_activeBrush;
  if (brush.coats.empty() ||
      (brush.pattern != StrokePattern::Solid && brush.pattern != StrokePattern::Custom)) {
    return false;
  }
  if (!IsPlainPen(brush)) return true;
  // A plain shape can still be painted differently from the brush color
  const BrushCoatSpec& coat = brush.coats.front();
  return coat.colorMode != CoatColorMode::InheritBase || coat.blendMode != CoatBlendMode::Normal ||
         coat.opacityScale != 1.0f || coat.hueOffsetDeg != 0.0f || coat.lightnessOffset != 0.0f;
}

// The guess as points, for hosts that draw it themselves.
const std::vector<StrokePoint>& InkEngine::GetPredictedPoints() const noexcept {
  ComputePredictedPoints();
  return m_predictedPointsBuffer;
}

// Four ways to build, by brush: with effects, a dot, a pattern, or a plain line. Only the last can
// keep the capsules it already has.
void InkEngine::SyncLiveCapsules() const {
  // Nothing changed since the last call: what is cached is still right
  if (!m_capsulesDirty) return;
  m_capsulesDirty = false;
  m_liveCoatEnds.clear();

  // Nothing drawn yet
  if (m_liveModeledPoints.empty()) {
    m_liveCapsules.clear();
    m_validLiveSegments = 0;
    return;
  }

  if (HasLiveEffects()) {
    // Effects run along the whole length, so line and predicted tail are built as one, from scratch
    ComputePredictedPoints();
    m_brushPointsBuffer.assign(m_liveModeledPoints.begin(), m_liveModeledPoints.end());
    if (m_predictedPointsBuffer.size() > 1) {  // Its first point is the line's last
      m_brushPointsBuffer.insert(m_brushPointsBuffer.end(), m_predictedPointsBuffer.begin() + 1,
                                 m_predictedPointsBuffer.end());
    }
    const double time = m_liveBuildTimeSec > 0.0 ? m_liveBuildTimeSec : m_lastPointTimeSec;
    BuildBrushCapsules(m_brushPointsBuffer, m_activeBrush, time, m_liveCapsules, 0.0,
                       &m_liveCoatEnds, &m_config);
    m_validLiveSegments = 0;
    return;
  }

  // The GPU wants one packed number, with the color already multiplied by its alpha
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
  // The two steps a->b and b->c
  const float abX = b.x - a.x, abY = b.y - a.y;
  const float bcX = c.x - b.x, bcY = c.y - b.y;
  const float ab = std::hypot(abX, abY);
  const float bc = std::hypot(bcX, bcY);
  if (ab <= 1e-4f || bc <= 1e-4f) return false;
  // Cosine of the angle between them: 1 is straight on, 0 a right angle
  return (abX * bcX + abY * bcY) / (ab * bc) < prediction.maxCurvatureCosTheta;
}

// Compares the direction of the last stretch of line with the stretch before it. Looking over a
// distance, not only at the newest step, catches a fast curve that never makes a sharp corner.
float InkEngine::TailShareForTurn() const noexcept {
  const float threshold = m_config.prediction.turnSuppressionThresholdRad;
  if (threshold <= 0.0f || m_liveModeledPoints.size() < 3) return 1.0f;

  // Length of each of the two stretches, turned from on-screen mm into world mm
  const double stretch = m_config.prediction.turnStretchMm / m_zoomScale;

  // Walks back from point `from` until a stretch has been covered
  const auto stepBack = [this, stretch](size_t from) {
    double travelled = 0.0;
    size_t i = from;
    while (i > 0 && travelled < stretch) {
      travelled += std::hypot(m_liveModeledPoints[i].x - m_liveModeledPoints[i - 1].x,
                              m_liveModeledPoints[i].y - m_liveModeledPoints[i - 1].y);
      --i;
    }
    return i;
  };
  const size_t end = m_liveModeledPoints.size() - 1;
  const size_t middle = stepBack(end);
  const size_t start = stepBack(middle);
  if (start == middle) return 1.0f;  // The line is still too short to have two stretches

  const StrokePoint& a = m_liveModeledPoints[start];
  const StrokePoint& b = m_liveModeledPoints[middle];
  const StrokePoint& c = m_liveModeledPoints[end];
  const double abX = b.x - a.x, abY = b.y - a.y;
  const double bcX = c.x - b.x, bcY = c.y - b.y;
  // The angle between the two stretches, 0 when straight
  const double bend = std::abs(std::atan2(abX * bcY - abY * bcX, abX * bcX + abY * bcY));
  return static_cast<float>(std::clamp(1.0 - bend / threshold, 0.0, 1.0));
}

// Makes the guess. In order: reasons not to guess, ask the modeler, cut the tail to a sensible
// length, narrow its tip.
void InkEngine::ComputePredictedPoints() const {
  // Work the tail out once per change, however often it is asked for. Every early return below
  // leaves it empty.
  if (!m_predictionDirty) return;
  m_predictionDirty = false;
  m_predictedPointsBuffer.clear();

  const auto& prediction = m_config.prediction;
  if (!prediction.enable || m_liveModeledPoints.empty()) return;
  // Guess nothing for a slow pen: there is little lag to hide, and the guess would jitter.
  // These limits are about the hand, so they are in mm on the screen.
  if (prediction.minSpeedMmPerSec > 0.0f &&
      m_modeledSpeedMmPerSec * m_zoomScale < prediction.minSpeedMmPerSec) {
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
  // headingX/Y: which way the pen moves. reachMm: how far ahead of it the tail may go.
  double headingX = 0.0, headingY = 0.0, reachMm = 0.0;
  const StylusInputPoint* pen = nullptr;
  // Which way the pen is going, from its last two samples
  if (m_activeStrokePoints.size() >= 2) {
    pen = &m_activeStrokePoints.back();
    const StylusInputPoint& before = m_activeStrokePoints[m_activeStrokePoints.size() - 2];
    headingX = pen->x - before.x;
    headingY = pen->y - before.y;
    const double step = std::hypot(headingX, headingY);
    const double dt = pen->timestampSec - before.timestampSec;
    const double speed =
        dt > 1e-4 ? std::min<double>(step / dt, m_modeledSpeedMmPerSec) : m_modeledSpeedMmPerSec;
    reachMm = speed * prediction.durationMs * 0.001 + prediction.extraReachMm / m_zoomScale;
    // Reach less far where the line bends
    if (prediction.shortenOnTurns) reachMm *= TailShareForTurn();
  }

  // The tail keeps the width of the ink's last point, so that its edges carry on from the stroke's
  const float tipRadius = m_liveModeledPoints.back().r;
  // Turn the modeler's guesses into points, the same way as real ones
  for (const auto& res : m_predictionResultsBuffer) {
    StrokePoint pt = ToStrokePoint(res);
    if (pen) {
      // Points still catching up, behind the pen, are always kept
      const double aheadX = pt.x - pen->x, aheadY = pt.y - pen->y;
      // A positive dot product means the point is in front of the pen
      const bool ahead = aheadX * headingX + aheadY * headingY > 0.0;
      if (ahead && std::hypot(aheadX, aheadY) > reachMm) break;
    }
    pt.r = tipRadius;
    m_predictedPointsBuffer.push_back(pt);
  }

  // Finish the tail with a point
  if (prediction.taperTip && m_predictedPointsBuffer.size() >= 2) {
    TaperTail(m_predictedPointsBuffer, prediction.tipTaperRatio, prediction.tipMaxSlope);
  }
}

// The guess, ready to draw.
void InkEngine::BuildPredictedCapsules() const {
  // Same idea as above, for the capsules of the tail
  if (!m_predictedCapsulesDirty) return;
  m_predictedCapsulesDirty = false;
  m_predictedCapsules.clear();

  ComputePredictedPoints();  // The capsules are made from the points

  // A solid tail would draw over the gaps of a patterned line. A brush with effects already has
  // its tail in the live capsules.
  if (m_predictedPointsBuffer.size() < 2 || m_activeBrush.pattern != StrokePattern::Solid ||
      HasLiveEffects()) {
    return;
  }

  CapsuleBuilder::BuildCapsuleInstances(
      m_predictedPointsBuffer, PackPremultipliedGpuColor(m_activeBrush.color), m_predictedCapsules);
  if (m_config.prediction.fadeEnable) {
    FadeTail(m_predictedCapsules, m_activeBrush.color, m_config.prediction.fadeStartMm,
             m_config.prediction.fadeEndAlpha);
  }
}

}  // namespace Folio
