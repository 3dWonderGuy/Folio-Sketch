// The life of a stroke: pen down, pen moves, pen up.
//
// InkEngine is declared in ink_engine.hpp and written in five files. Read them in this order:
//   ink_engine.cpp           this file: settings, begin, append, finish, cancel
//   ink_engine_modeling.cpp  pen samples through the modeler into points with a width
//   ink_engine_drawing.cpp   what to draw while the pen is down, including the prediction
//   ink_engine_snapping.cpp  turning the stroke into a shape
//   ink_engine_brushes.cpp   brushes, stored strokes and shape recognition

#include "engine/ink_engine.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

#include <ink_stroke_modeler/stroke_modeler.h>

#include "engine/physics/ink_physics_bridge.hpp"
#include "engine/physics/ink_stroke_finisher.hpp"
#include "engine/post_processing/stroke_post_processor.hpp"

namespace Folio {

// Ready to draw with the default settings.
InkEngine::InkEngine() : m_physicsBridge(std::make_unique<InkPhysicsBridge>()) {
  // Set memory aside now, so that the lists don't have to grow while the user draws. A longer
  // stroke still works: they grow then.
  m_activeStrokePoints.reserve(4096);
  m_liveModeledPoints.reserve(8192);
  m_physicsResultsBuffer.reserve(64);
  m_predictionResultsBuffer.reserve(64);
  m_predictedPointsBuffer.reserve(64);

  UpdatePhysicsParams();
  UpdateEvalConfig();
}

InkEngine::~InkEngine() = default;

// ---------------------------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------------------------

// Two copies of the settings have to follow: the one combined with the brush, and the modeler's.
void InkEngine::SetConfig(const InkingConfig& config) {
  // Settings are not meant to change while the pen is down: the modeler starts over with them and
  // would cut the stroke short. Should it happen anyway, drop the stroke cleanly.
  if (m_isStrokeActive) CancelStroke();
  m_config = config;
  UpdateEvalConfig();
  UpdatePhysicsParams();
}

// Combines the settings with the brush's own switches. Runs at every pen down, as the brush may
// differ.
void InkEngine::UpdateEvalConfig() noexcept {
  m_evalConfig = m_config;
  auto& dynamics = m_evalConfig.dynamics;
  // Pressure and speed need both the settings and the brush to say yes. Tilt needs only one.
  dynamics.usePressure = dynamics.usePressure && m_activeBrush.usePressure;
  dynamics.useVelocity = dynamics.useVelocity && m_activeBrush.useVelocity;
  dynamics.useTilt = dynamics.useTilt || m_activeBrush.useTilt;

  // A brush may want less thinning by speed than the settings, and its own thin start
  const float thinning = std::clamp(m_activeBrush.speedThinning, 0.0f, 1.0f);
  dynamics.velocityMinWidthRatio = 1.0f - thinning * (1.0f - dynamics.velocityMinWidthRatio);
  if (m_activeBrush.startPointWidths > 0.0f) {
    dynamics.startTaperWidths = m_activeBrush.startPointWidths;
  }
}

// Only when the settings change: it restarts the modeler. Each stroke just resets it.
void InkEngine::UpdatePhysicsParams() { m_physicsBridge->UpdateConfig(m_config); }

// ---------------------------------------------------------------------------------------------
// Pen down, pen moves
// ---------------------------------------------------------------------------------------------

// Pen down: start clean, set the clocks, put down a dot, then start the modeler.
void InkEngine::BeginStroke(double worldX, double worldY, float pressure, double timeSec,
                            const Brush& brush, float zoomScale, float tiltX, float tiltY) {
  CancelStroke();  // Drops any unfinished stroke and clears what was left of the last one

  m_isStrokeActive = true;
  m_activeBrush = brush;
  UpdateEvalConfig();
  // A zoom of 0 or less makes no sense; fall back to 1
  m_zoomScale = zoomScale > 0.001f ? zoomScale : 1.0f;

  // Every clock starts at the touch-down time
  m_lastPointTimeSec = m_lastModeledTimeSec = m_modelTimeSec = m_fedTimeSec = timeSec;
  m_restUsedSec = 0.0;
  m_restX = worldX;
  m_restY = worldY;
  RestartHold(worldX, worldY, timeSec);

  const StylusInputPoint sample{{worldX, worldY}, pressure, timeSec, 0.0f, tiltX, tiltY};
  m_activeStrokePoints.push_back(sample);

  // Put a mark down at once, so ink appears without waiting for the modeler
  const float startPressure = sample.pressure >= 0.0f ? sample.pressure : kDefaultPressure;
  m_liveModeledPoints.push_back(StrokePoint(sample.x, sample.y,
                                            WidthForPressure(startPressure) * 0.5f, startPressure,
                                            sample.tiltX, sample.tiltY, timeSec));
  m_fullRadiusMm = m_liveModeledPoints.back().r;
  m_isStarting = m_evalConfig.dynamics.usePressure;
  if (m_isStarting) UpdateThinStart();
  m_capsulesDirty = true;

  // Last, give the touch-down to the modeler, which starts its own state for this stroke
  m_physicsBridge->Reset(m_zoomScale);
  if (m_physicsBridge->ProcessTouchDown(sample, m_physicsResultsBuffer)) {
    ProcessPhysicsResults(m_physicsResultsBuffer);
  }
  MarkPredictionDirty();
}

// Pen moved. In order: is it still holding, keep the sample, smooth it, mark the guess as out of
// date. Nothing is built for drawing here; that waits until the host asks.
void InkEngine::AppendPoint(double worldX, double worldY, float pressure, double timeSec,
                            float tiltX, float tiltY) {
  if (!m_isStrokeActive) return;
  if (m_isSnapped) {
    DragSnappedShape(worldX, worldY);
    return;
  }

  // Moving further than this on screen means the pen is no longer being held still
  if (std::hypot(worldX - m_holdX, worldY - m_holdY) * m_zoomScale >
      m_config.shapeSnapping.movementThresholdMm) {
    RestartHold(worldX, worldY, timeSec);
  }

  // Some drivers send events out of order. Time never goes backwards.
  timeSec = std::max(timeSec, m_lastPointTimeSec);
  m_lastPointTimeSec = timeSec;

  const StylusInputPoint sample{{worldX, worldY}, pressure, timeSec, 0.0f, tiltX, tiltY};
  // Keep the pen sample as it arrived
  m_activeStrokePoints.push_back(sample);

  // Smooth it. Speed, turn angle and width are worked out on what comes back.
  StylusInputPoint modelSample;
  if (ToModelSample(sample, modelSample) &&
      m_physicsBridge->ProcessMotion(modelSample, m_physicsResultsBuffer)) {
    ProcessPhysicsResults(m_physicsResultsBuffer);
  }
  // The guess was made before this sample, so it is out of date
  MarkPredictionDirty();
}

// The pen moved on, so the wait for a shape snap starts again from here.
void InkEngine::RestartHold(double worldX, double worldY, double timeSec) noexcept {
  m_holdX = worldX;
  m_holdY = worldY;
  m_holdSinceSec = timeSec;
  m_holdSpent = false;
}

// Only marks it. The guess itself is made when the host asks what to draw.
void InkEngine::MarkPredictionDirty() noexcept {
  if (!m_config.prediction.enable) return;
  m_predictionDirty = true;
  m_predictedCapsulesDirty = true;
  if (HasLiveEffects()) m_capsulesDirty = true;  // Their capsules include the tail
}

// ---------------------------------------------------------------------------------------------
// Pen up
// ---------------------------------------------------------------------------------------------

// Pen up: let the ink catch up, handle a tap, copy the line out, clean up the copy.
FinishedStrokeData InkEngine::FinishStroke() {
  if (!m_isStrokeActive) return {};
  // A shape needs none of the steps below
  if (m_isSnapped) return FinishSnappedStroke();

  // Let the modeler catch up with where the pen lifted
  StylusInputPoint liftSample;
  ToModelSample(m_activeStrokePoints.back(), liftSample);  // The lift always reaches the modeler
  if (m_physicsBridge->ProcessTouchUp(liftSample, m_physicsResultsBuffer)) {
    ProcessPhysicsResults(m_physicsResultsBuffer);
  }

  // No more line will come, so a short one is a dot after all
  m_dotShare = 1.0f;
  if (m_isStarting) UpdateThinStart();

  // A tap that never moved becomes a single dot
  const float firstPressure = m_activeStrokePoints.front().pressure;
  const float tapWidth = WidthForPressure(firstPressure >= 0.0f ? firstPressure : kDefaultPressure);
  InkStrokeFinisher::ResolveSingleTapEdgeCase(m_activeStrokePoints, tapWidth, m_liveModeledPoints);

  // Copied, not moved, so that the engine keeps the memory it set aside
  FinishedStrokeData data;
  data.brush = m_activeBrush;
  if (m_config.postProcessing.keepRawPoints) data.rawModeledPoints = m_liveModeledPoints;
  data.modeledPoints = m_liveModeledPoints;
  CleanUpFinishedPoints(data.modeledPoints);

  CancelStroke();
  return data;
}

// A snapped stroke is already final: smoothing it would bend the shape.
FinishedStrokeData InkEngine::FinishSnappedStroke() {
  FinishedStrokeData data;
  data.brush = m_activeBrush;
  data.shape = m_snapShape;
  if (m_config.postProcessing.keepRawPoints) {
    data.rawModeledPoints = std::move(m_freehandPoints);  // What was drawn before it snapped
  }
  data.modeledPoints = m_liveModeledPoints;
  CancelStroke();
  return data;
}

// The order matters. The taper sets widths, the smoothing then evens them. The thin start and the
// sharp end wait until after that, or the smoothing would make them thick again. Dropping points
// comes last, when nothing changes any more.
void InkEngine::CleanUpFinishedPoints(std::vector<StrokePoint>& points) const {
  // Back to the full width at the start
  const size_t thinned = std::min(points.size(), m_startFullRadiiMm.size());
  for (size_t i = 0; i < thinned; ++i) points[i].r = m_startFullRadiiMm[i];

  // Thins the end of the stroke, if the settings ask for it
  InkStrokeFinisher::ApplyTailTaper(m_config, m_activeBrush, points);

  // Rounds sharp bumps in the width
  const auto& dynamics = m_config.dynamics;
  if (dynamics.enableGaussianRadiusSmoothing && points.size() > 2) {
    StrokePostProcessor::SmoothRadiiGaussian(points, dynamics.radiusSmoothingKernelSigmaMm,
                                             dynamics.radiusSmoothingPasses);
  }

  ThinStart(points, 1.0f);
  SharpenEnd(points);

  // Drops points that add nothing to a straight run
  const auto& post = m_config.postProcessing;
  if (post.enableSimplification && points.size() > 2) {
    points = StrokePostProcessor::Simplify(points, post.simplificationToleranceMm,
                                           post.simplificationMaxTurnDeg,
                                           post.simplificationRadiusTolerance);
    points.shrink_to_fit();  // Or the dropped points' memory stays held
  }
}

// Also the clean-up after a finished stroke, so it resets everything a stroke leaves behind.
void InkEngine::CancelStroke() {
  m_isStrokeActive = false;
  m_activeStrokePoints.clear();
  m_liveModeledPoints.clear();
  m_physicsResultsBuffer.clear();

  // What the next stroke would otherwise inherit
  m_modeledSpeedMmPerSec = 0.0f;
  m_speedWidthFactor = 1.0f;
  m_fullRadiusMm = 0.0f;
  m_isStarting = false;
  m_dotShare = 0.0f;
  m_landingSpeed = 0.0f;
  m_startFullRadiiMm.clear();
  m_lastPointTimeSec = 0.0;
  m_lastHeadingRad = 0.0f;
  m_hasHeading = false;
  m_currentTurnAngleRad = 0.0f;

  // Drawing data. clear() keeps the memory for the next stroke.
  m_liveCapsules.clear();
  m_capsulesDirty = false;
  m_validLiveSegments = 0;
  m_liveCoatEnds.clear();
  m_liveBuildTimeSec = 0.0;

  m_predictionResultsBuffer.clear();
  HidePrediction();

  m_isSnapped = false;
  m_holdSpent = false;
  m_freehandPoints.clear();
  m_snapShape = {};
}

// A pen that stops sends nothing, so the tail would hang ahead of it. This removes a tail that has
// become too old.
bool InkEngine::DropStalePrediction(double nowSec) noexcept {
  const float limitMs = m_config.prediction.staleAfterMs;
  if (!m_isStrokeActive || limitMs <= 0.0f) return false;
  // m_lastPointTimeSec is when the newest sample was made
  if ((nowSec - m_lastPointTimeSec) * 1000.0 <= limitMs) return false;
  // Nothing to remove: already dropped, or there never was a tail
  if (!m_predictionDirty && m_predictedPointsBuffer.empty()) return false;
  HidePrediction();  // The next sample brings the prediction back
  return true;
}

// Empties the guess and marks it as up to date, so that it stays empty until the next sample.
void InkEngine::HidePrediction() noexcept {
  if (HasLiveEffects()) m_capsulesDirty = true;  // Rebuilt without the tail
  m_predictedPointsBuffer.clear();
  m_predictedCapsules.clear();
  m_predictionDirty = false;
  m_predictedCapsulesDirty = false;
}

}  // namespace Folio
