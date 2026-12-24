/**
 * =========================================================================================
 * @file src/engine/ink_engine.cpp
 * @brief Core Vector Inking Engine & Stroke Modeler Orchestrator
 * =========================================================================================
 */

#include "engine/ink_engine.hpp"
#include "engine/brush/brush_serialization.hpp"
#include "engine/stylus_dynamics.hpp"
#include "engine/brush/brush_composer.hpp"
#include "engine/post_processing/stroke_post_processor.hpp"
#include "engine/post_processing/shape_recognizer.hpp"
#include "engine/physics/ink_physics_bridge.hpp"
#include "engine/physics/ink_stroke_finisher.hpp"

#include <ink_stroke_modeler/stroke_modeler.h>
#include <algorithm>
#include <cmath>

namespace Folio {

namespace sm = ink::stroke_model;

// -----------------------------------------------------------------------------
// CONSTRUCTION & INITIALIZATION
// -----------------------------------------------------------------------------

InkEngine::InkEngine() {
    m_physicsBridge = std::make_unique<InkPhysicsBridge>();

    // Pre-allocate working vectors to prevent dynamic allocations during drawing
    m_activeStrokePoints.reserve(4096);
    m_liveModeledPoints.reserve(8192);
    m_physicsResultsBuffer.reserve(64);
    m_predictionResultsBuffer.reserve(64);
    m_predictedPointsBuffer.reserve(64);

    UpdatePhysicsParams();
    UpdateEvalConfig();
}

InkEngine::~InkEngine() = default;

// -----------------------------------------------------------------------------
// 1. INKING LIFECYCLE
// -----------------------------------------------------------------------------

void InkEngine::BeginStroke(double worldX, double worldY, float pressure, double timeSec,
                            const Brush& brush, float zoomScale, float tiltX, float tiltY) {
    CancelStroke();
 
    // null-pointer safety guard
    if (!m_physicsBridge) {
        m_physicsBridge = std::make_unique<InkPhysicsBridge>();
        UpdatePhysicsParams();
    }

    m_isStrokeActive = true;
    m_activeBrush = brush;
    UpdateEvalConfig();
    m_zoomScale = zoomScale > 0.001f ? zoomScale : 1.0f;

    /// -- Seeds the raw point buffer with the initial touch down and resets all kinematic variables

    // 1. Record initial stylus touchdown sample
    StylusInputPoint startPt{{worldX, worldY}, pressure, timeSec, 0.0f, tiltX, tiltY};
    m_activeStrokePoints.push_back(startPt);

    // 2. Initialize temporal dynamics tracking for acceleration and corner compensation
    m_modeledSpeedMmPerSec = 0.0f;
    m_speedWidthFactor = 1.0f;
    m_lastPointTimeSec = timeSec;
    m_lastModeledTimeSec = timeSec;
    m_modelTimeSec = m_fedTimeSec = timeSec;
    m_restUsedSec = 0.0;
    m_restX = worldX;
    m_restY = worldY;
    m_lastHeadingRad = 0.0f;
    m_hasHeading = false;
    m_currentTurnAngleRad = 0.0f;

    // 3. Compute initial line width (initial safety check for negative pressure values)
    float startPressure = (startPt.pressure >= 0.0f) ? startPt.pressure : kDefaultPressure;
    float dynamicWidth = EvaluateTapWidth(startPressure);

    // 4. Seed immediate touchdown point into modeled centerline (0ms visual feedback while filter buffers;
    //    capsule/dab geometry is built lazily by the active renderer or brush composer)
    StrokePoint dotPt(startPt.x, startPt.y, dynamicWidth * 0.5f, startPressure, startPt.tiltX, startPt.tiltY, timeSec);
    m_liveModeledPoints.push_back(dotPt);
    m_capsulesDirty = true;
    m_validLiveSegments = 0;

    m_isSnapped = false;
    m_holdSpent = false;
    m_holdX = worldX;
    m_holdY = worldY;
    m_holdSinceSec = timeSec;

    // 5. Seed the touchdown event into physics solver
    m_physicsBridge->Reset();
    if (m_physicsBridge->ProcessTouchDown(startPt, m_physicsResultsBuffer)) {
        ProcessPhysicsResults(m_physicsResultsBuffer);
    }

    // check if prediction is enabled and mark prediction as dirty to trigger a recalculation
    if (m_config.prediction.enable) {
        m_predictionDirty = true;
    }
}

void InkEngine::AppendPoint(double worldX, double worldY, float pressure, double timeSec,
                            float tiltX, float tiltY) {

    // null-pointer safety guard
    if (!m_isStrokeActive || !m_physicsBridge) return;
    if (m_isSnapped) {
        AdjustSnappedShape(worldX, worldY);
        return;
    }

    // Hold-to-snap: moving beyond the threshold (measured on screen) restarts the timer
    if (std::hypot(worldX - m_holdX, worldY - m_holdY) * m_zoomScale > m_config.shapeSnapping.movementThresholdMm) {
        m_holdX = worldX;
        m_holdY = worldY;
        m_holdSinceSec = timeSec;
        m_holdSpent = false;
    }

    // 1. Enforce monotonic timestamp so out-of-order OS/driver events never move time backward
    timeSec = std::max(timeSec, m_lastPointTimeSec);
    m_lastPointTimeSec = timeSec;

    // 2. Record the new stylus sample into the raw point buffer
    StylusInputPoint pt{{worldX, worldY}, pressure, timeSec, 0.0f, tiltX, tiltY};
    m_activeStrokePoints.push_back(pt);

    // 3. Feed physics modeler (kinematic speed, heading, and turn-angle state are updated on modeled results)
    StylusInputPoint modelPt;
    if (ToModelSample(pt, modelPt) && m_physicsBridge->ProcessMotion(modelPt, m_physicsResultsBuffer)) {
        ProcessPhysicsResults(m_physicsResultsBuffer);
    }

    // 4. Mark prediction as dirty 
    if (m_config.prediction.enable) {
        m_predictionDirty = true;
    }
}

bool InkEngine::ToModelSample(const StylusInputPoint& pt, StylusInputPoint& out) {
    // A pen that stops mid-stroke lets the spring carry the tip back onto it, and leaving again
    // from there draws a hook. So the modeler only sees the first few milliseconds of a pause.
    constexpr double kEventsStoppedSec = 0.02;  // a longer silence means the pen sent nothing while resting
    constexpr double kResumeStepSec = 0.004;

    const double limit = m_config.physics.restTimeLimitMs * 0.001;
    const double nowSec = pt.timestampSec;
    double step = std::max(0.0, nowSec - m_fedTimeSec);
    bool feed = true;

    if (limit > 0.0) {
        if (std::hypot(pt.x - m_restX, pt.y - m_restY) < m_config.physics.restRadiusMm) {
            step = std::clamp(limit - m_restUsedSec, 0.0, step);
            feed = step > 1e-6;
            m_restUsedSec += step;
        } else {
            if (step > kEventsStoppedSec) step = std::max(limit - m_restUsedSec, kResumeStepSec);
            m_restUsedSec = 0.0;
            m_restX = pt.x;
            m_restY = pt.y;
        }
    }

    if (feed) {
        m_fedTimeSec = nowSec;
        m_modelTimeSec += step;
    }
    out = StylusInputPoint{{pt.x, pt.y}, pt.pressure, m_modelTimeSec, 0.0f, pt.tiltX, pt.tiltY};
    return feed;
}

void InkEngine::HidePrediction() noexcept {
    m_predictedPointsBuffer.clear();
    m_predictedCapsules.clear();
    m_predictionDirty = false;
    m_predictedCapsulesDirty = false;
}

FinishedStrokeData InkEngine::FinishStroke() {
    
    // null-pointer safety guard
    if (!m_isStrokeActive) return {};

    // A snapped stroke is already final: no lift physics or smoothing that would bend the shape
    if (m_isSnapped) {
        FinishedStrokeData snapped;
        snapped.shape = m_snapShape;
        snapped.rawModeledPoints = std::move(m_freehandPoints);
        snapped.modeledPoints = std::move(m_liveModeledPoints);
        snapped.liveSegments = InkStrokeFinisher::BuildCollisionSegments(snapped.modeledPoints);
        CancelStroke();
        return snapped;
    }

    // Ensure physics bridge is initialized (lazy allocation)
    if (!m_physicsBridge) {
        m_physicsBridge = std::make_unique<InkPhysicsBridge>();
        UpdatePhysicsParams();
    }

    // Stage 1: Flush lingering physics inertia on pen lift
    if (!m_activeStrokePoints.empty()) {
    
        m_predictedPointsBuffer.clear();
        StylusInputPoint upPt;
        ToModelSample(m_activeStrokePoints.back(), upPt); // the lift always reaches the modeler
        if (m_physicsBridge->ProcessTouchUp(upPt, m_physicsResultsBuffer)) {

            ProcessPhysicsResults(m_physicsResultsBuffer);
        }
    }

    // Stage 2: Handle stationary tap edge-case (synthesizes single dot if no lateral movement occurred)
    const float tapPressure = (!m_activeStrokePoints.empty() && m_activeStrokePoints.front().pressure >= 0.0f)
                                  ? m_activeStrokePoints.front().pressure
                                  : kDefaultPressure;
    const float tapWidth = EvaluateTapWidth(tapPressure);
    InkStrokeFinisher::ResolveSingleTapEdgeCase(m_activeStrokePoints, tapWidth, m_liveModeledPoints);

    // Capture raw modeled points before any destructive post-processing stages
    std::vector<StrokePoint> rawPointsBeforePost = m_liveModeledPoints;

    // Stage 3: Optional Tail Tapering (for high-latency stylus devices))
    InkStrokeFinisher::ApplyTailTaper(m_config, m_activeBrush, m_liveModeledPoints);

    // Stage 3.5: Spatial Gaussian Radius Smoothing (Rounds sharp spikes into smooth hills)
    if (m_config.dynamics.enableGaussianRadiusSmoothing && m_liveModeledPoints.size() > 2) {
        StrokePostProcessor::SmoothRadiiGaussian(
            m_liveModeledPoints,
            m_config.dynamics.radiusSmoothingKernelSigmaMm,
            m_config.dynamics.radiusSmoothingPasses);
    }

    // Stage 4: Post-processing simplification (decimates redundant collinear vertices)
    if (m_config.postProcessing.enableSimplification && m_liveModeledPoints.size() > 2) {
        m_liveModeledPoints = StrokePostProcessor::Simplify(
            m_liveModeledPoints,
            m_config.postProcessing.simplificationToleranceMm,
            m_config.postProcessing.simplificationMaxTurnDeg,
            m_config.postProcessing.simplificationRadiusTolerance);
    }

    // Stage 5: Package finished stroke data
    FinishedStrokeData data;
    data.brush = m_activeBrush;
    data.rawModeledPoints = std::move(rawPointsBeforePost);
    data.modeledPoints = std::move(m_liveModeledPoints);
    data.liveSegments  = InkStrokeFinisher::BuildCollisionSegments(data.modeledPoints);

    // Stage 6: Reset active state for next stroke
    CancelStroke();
    return data;
}

void InkEngine::CancelStroke() {
    m_activeStrokePoints.clear();
    m_liveModeledPoints.clear();
    m_physicsResultsBuffer.clear();
    m_predictionResultsBuffer.clear();
    m_predictedPointsBuffer.clear();
    m_liveCapsules.clear();
    m_predictedCapsules.clear();
    m_validLiveSegments = 0;
    m_capsulesDirty = false;
    m_predictionDirty = false;
    m_modeledSpeedMmPerSec = 0.0f;
    m_speedWidthFactor = 1.0f;
    m_lastPointTimeSec = 0.0;
    m_lastHeadingRad = 0.0f;
    m_hasHeading = false;
    m_currentTurnAngleRad = 0.0f;
    m_isStrokeActive = false;
    m_isSnapped = false;
    m_holdSpent = false;
    m_freehandPoints.clear();
    m_snapShape = {};
}

bool InkEngine::ReplaceStroke(std::vector<StrokePoint> points) {
    if (!m_isStrokeActive || points.size() < 2) return false;
    if (!m_isSnapped) m_freehandPoints = std::move(m_liveModeledPoints);
    m_snapShape = {};
    for (auto& p : points) p.timestampSec = m_lastPointTimeSec;
    m_liveModeledPoints = std::move(points);
    m_isSnapped = true;
    HidePrediction();
    m_liveCapsules.clear();
    m_validLiveSegments = 0;
    m_capsulesDirty = true;
    return true;
}

ShapeRecognitionResult InkEngine::SnapStroke() {
    if (!m_isStrokeActive) return {};
    ShapeRecognitionResult shape = RecognizeShape(m_liveModeledPoints);
    if (shape.type != RecognizedShapeType::None) SnapToShape(shape.shape);
    return shape;
}

bool InkEngine::SnapToShape(const ShapeDefinition& shape) {
    if (!m_isStrokeActive || shape.kind == ShapeKind::None || m_liveModeledPoints.empty()) return false;

    float radius = m_snapRadius;
    if (!m_isSnapped) {
        radius = 0.0f;
        for (const auto& p : m_liveModeledPoints) radius += p.r;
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

void InkEngine::AdjustSnappedShape(double worldX, double worldY) {
    if (m_snapShape.kind == ShapeKind::None) return; // replaced with raw points: nothing to adjust

    // Ignore the jitter of a resting or lifting pen
    if (!m_snapAdjusting) {
        const double moved = std::hypot(worldX - m_snapAnchor.x, worldY - m_snapAnchor.y) * m_zoomScale;
        if (moved <= m_config.shapeSnapping.movementThresholdMm) return;
        m_snapAdjusting = true;
    }

    constexpr double kPi = 3.14159265358979323846;
    const double snapRad = m_config.shapeSnapping.axisSnapAngleDeg * kPi / 180.0;
    const auto straighten = [&](double angle) {
        const double nearest = std::round(angle / (kPi / 4.0)) * (kPi / 4.0);
        return std::abs(angle - nearest) <= snapRad ? nearest : angle;
    };

    ShapeDefinition shape = m_snapBase;
    if (shape.kind == ShapeKind::Line) {
        // The start stays put, the end follows the pen
        const double hx = 0.5 * shape.width * std::cos(shape.rotationRad);
        const double hy = 0.5 * shape.width * std::sin(shape.rotationRad);
        const Point2D start{shape.center.x - hx, shape.center.y - hy};
        const double length = std::hypot(worldX - start.x, worldY - start.y);
        const double angle = straighten(std::atan2(worldY - start.y, worldX - start.x));
        shape = ShapeFromLine(start, {start.x + length * std::cos(angle), start.y + length * std::sin(angle)});
    } else {
        // Size and rotation follow the pen around the centre
        const double ax = m_snapAnchor.x - shape.center.x, ay = m_snapAnchor.y - shape.center.y;
        const double bx = worldX - m_snapOffset.x - shape.center.x, by = worldY - m_snapOffset.y - shape.center.y;
        const double from = std::hypot(ax, ay), to = std::hypot(bx, by);
        if (from < 1.0) return; // too close to the centre to give a stable direction
        const double scale = std::max(to / from, 0.05);
        ScaleShape(shape, scale, scale);
        if (to >= 1.0) {
            shape.rotationRad = straighten(shape.rotationRad + std::atan2(ax * by - ay * bx, ax * bx + ay * by));
        }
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
    m_liveModeledPoints = BuildShapeStroke(m_snapShape, m_snapRadius);
    for (auto& p : m_liveModeledPoints) p.timestampSec = m_lastPointTimeSec;
    m_liveCapsules.clear();
    m_validLiveSegments = 0;
    m_capsulesDirty = true;
}

float InkEngine::UpdateHoldToSnap(double nowSec) {
    if (!IsHoldPending()) return 0.0f;

    // A tap or a tiny mark held still is not a shape
    float length = 0.0f;
    for (size_t i = 1; i < m_liveModeledPoints.size() && length < 5.0f; ++i) {
        length += static_cast<float>(std::hypot(m_liveModeledPoints[i].x - m_liveModeledPoints[i - 1].x,
                                                m_liveModeledPoints[i].y - m_liveModeledPoints[i - 1].y));
    }
    if (length < 5.0f) return 0.0f;

    const double duration = std::max(0.05f, m_config.shapeSnapping.holdDwellDurationSec);
    const float progress = static_cast<float>(std::clamp((nowSec - m_holdSinceSec) / duration, 0.0, 1.0));
    if (progress >= 1.0f) {
        m_holdSpent = true;
        SnapStroke();
    }
    return progress;
}

// -----------------------------------------------------------------------------
// 2. STATE & GEOMETRY ACCESSORS
// -----------------------------------------------------------------------------

const std::vector<CapsuleInstance>& InkEngine::GetLiveCapsules() const noexcept {

    if (m_capsulesDirty) {
        SyncLiveCapsules();
    }

    return m_liveCapsules;
}

const std::vector<CapsuleInstance>& InkEngine::GetPredictedCapsules() const noexcept {

    if (m_predictedCapsulesDirty) {
        BuildPredictedCapsules();
    }

    return m_predictedCapsules;
}

const std::vector<StrokePoint>& InkEngine::GetPredictedPoints() const noexcept {

    if (m_predictionDirty) {
        ComputePredictedPoints();
    }

    return m_predictedPointsBuffer;
}

// Catches m_liveCapsules up with the newest not-yet-rendered modeled points when the GPU asks for them.
void InkEngine::SyncLiveCapsules() const {

    // Check if the live capsule cache is dirty
    if (!m_capsulesDirty) return;
    m_capsulesDirty = false;

    // If there are no modeled points, clear the capsule cache and reset the valid segment count
    if (m_liveModeledPoints.empty()) {

        m_liveCapsules.clear();
        m_validLiveSegments = 0;
        return;
    }

    // If there is only one modeled point, build a single capsule instance and reset the valid segment count
    if (m_liveModeledPoints.size() == 1) {

        CapsuleBuilder::BuildCapsuleInstances(
            m_liveModeledPoints, PackPremultipliedGpuColor(m_activeBrush.color), m_liveCapsules);
        m_validLiveSegments = 0;
        return;
    }

    // Dashes and dots are rebuilt whole: their count does not follow the point count
    if (m_activeBrush.pattern != StrokePattern::Solid) {
        CapsuleBuilder::BuildPatternedCapsules(m_liveModeledPoints, PackPremultipliedGpuColor(m_activeBrush.color),
                                               m_activeBrush.pattern, m_liveCapsules, 0.5 * m_activeBrush.widthMm);
        m_validLiveSegments = 0;
        return;
    }

    // Incremental build from m_validLiveSegments for O(1) per-packet append efficiency
    CapsuleBuilder::BuildCapsuleInstances(
        m_liveModeledPoints, PackPremultipliedGpuColor(m_activeBrush.color), m_liveCapsules, m_validLiveSegments);
    m_validLiveSegments = m_liveCapsules.size();
}

// Extrapolates future centerline points lazily on demand (capsule-free for universal consumers).
void InkEngine::ComputePredictedPoints() const {
    if (!m_predictionDirty) return;
    m_predictionDirty = false;
    m_predictedPointsBuffer.clear();

    // Early exit if prediction is disabled, no modeled points exist, or physics bridge is uninitialized
    if (!m_config.prediction.enable || m_liveModeledPoints.empty() || !m_physicsBridge) {
        return;
    }

    // Dynamic suppression: If moving below minimum speed, or executing a sharp turn, suppress lookahead prediction
    if (m_config.prediction.minSpeedMmPerSec > 0.0f && m_modeledSpeedMmPerSec < m_config.prediction.minSpeedMmPerSec) {
        return;
    }

    // Dynamic suppression: If the current turn angle exceeds the configured threshold, suppress lookahead prediction
    if (m_config.prediction.suppressOnTurns) {

        // Suppress prediction if the current turn angle exceeds the configured threshold
        if (m_currentTurnAngleRad > m_config.prediction.turnSuppressionThresholdRad) {
            return;
        }

        // Suppress prediction if the last three modeled points form a sharp corner (cosine of angle below threshold)
        if (m_liveModeledPoints.size() >= 3) {

            const auto& p1 = m_liveModeledPoints[m_liveModeledPoints.size() - 3];
            const auto& p2 = m_liveModeledPoints[m_liveModeledPoints.size() - 2];
            const auto& p3 = m_liveModeledPoints.back();
            float v1x = p2.x - p1.x, v1y = p2.y - p1.y;
            float v2x = p3.x - p2.x, v2y = p3.y - p2.y;
            float speed1 = std::hypot(v1x, v1y);
            float speed2 = std::hypot(v2x, v2y);

            // Only compute the cosine of the angle if both segments have non-zero length to avoid division by zero
            if (speed1 > 1e-4f && speed2 > 1e-4f) {

                float cosTheta = (v1x * v2x + v1y * v2y) / (speed1 * speed2);

                // If the cosine of the angle is below the configured threshold, suppress prediction to avoid whiskers
                if (cosTheta < m_config.prediction.maxCurvatureCosTheta) {

                    return; // Sharp direction change: cut prediction lookahead to eliminate whiskers
                }
            }
        }
    }

    // If we reach this point, prediction is enabled, the physics bridge is initialized, and the current stroke state allows for lookahead prediction. 
    // We can now invoke the physics bridge to generate predicted points based on the current modeled trajectory.
    if (!m_physicsBridge->Predict(m_predictionResultsBuffer)) {
        return;
    }

    m_predictedPointsBuffer.reserve(m_predictionResultsBuffer.size() + 1);
    m_predictedPointsBuffer.push_back(m_liveModeledPoints.back());

    // Reach limit: the tail may not run further ahead of the real pen than the pen itself would travel
    // in the lookahead time. The slower of model and raw speed is used, so a braking pen cuts it short.
    double headingX = 0.0, headingY = 0.0, reachMm = 0.0;
    const StylusInputPoint* pen = nullptr;
    if (m_activeStrokePoints.size() >= 2) {
        pen = &m_activeStrokePoints.back();
        const auto& before = m_activeStrokePoints[m_activeStrokePoints.size() - 2];
        headingX = pen->x - before.x;
        headingY = pen->y - before.y;
        const double step = std::hypot(headingX, headingY);
        const double dt = pen->timestampSec - before.timestampSec;
        const double speed = dt > 1e-4 ? std::min<double>(step / dt, m_modeledSpeedMmPerSec) : m_modeledSpeedMmPerSec;
        reachMm = speed * m_config.prediction.durationMs * 0.001 + 0.3;
    }

    // Convert predicted physics results into StrokePoint instances and append them to the predicted points buffer
    // The tail keeps the width of the last confirmed point, so its edges continue the stroke's edges.
    // Working out a width of its own made it narrower than the stroke it grew from.
    const float tipRadius = m_liveModeledPoints.back().r;
    for (const auto& res : m_predictionResultsBuffer) {
        StrokePoint pt = ToStrokePoint(res);

        // Points still catching up (behind the pen) are always kept
        if (pen) {
            const double aheadX = pt.x - pen->x, aheadY = pt.y - pen->y;
            if (aheadX * headingX + aheadY * headingY > 0.0 && std::hypot(aheadX, aheadY) > reachMm) break;
        }

        pt.r = tipRadius;
        m_predictedPointsBuffer.push_back(pt);
    }

    // Build GPU capsule instances from the predicted points for rendering
    const size_t totalPredPts = m_predictedPointsBuffer.size();
    if (totalPredPts >= 2) {

        // Taper the tail to a point. The narrowing is measured over distance from the stroke's full width, and
        // limited so the tip circle never sits inside the stroke's round end: the sides of the taper then
        // start at the stroke's outer edges instead of poking out from within it.
        if (m_config.prediction.taperTip) {
            const auto step = [this](size_t i) {
                return static_cast<float>(std::hypot(m_predictedPointsBuffer[i].x - m_predictedPointsBuffer[i - 1].x,
                                                     m_predictedPointsBuffer[i].y - m_predictedPointsBuffer[i - 1].y));
            };
            float tailLength = 0.0f;
            for (size_t i = 1; i < totalPredPts; ++i) tailLength += step(i);

            constexpr float kMaxTaperSlope = 0.5f; // radius lost per mm of tail
            const float baseR = m_predictedPointsBuffer.front().r;
            const float minRatio = std::clamp(m_config.prediction.tipTaperRatio, 0.0f, 1.0f);
            const float tipR = std::max(baseR * minRatio, baseR - kMaxTaperSlope * tailLength);

            float travelled = 0.0f;
            for (size_t i = 1; i < totalPredPts && tailLength > 1e-4f; ++i) {
                travelled += step(i);
                m_predictedPointsBuffer[i].r = baseR + (tipR - baseR) * (travelled / tailLength);
            }
        }
    }
}

// Builds predictive GPU capsules and distance-attenuated alpha fade when the GPU asks for them.
void InkEngine::BuildPredictedCapsules() const {

    if (!m_predictedCapsulesDirty) return;
    m_predictedCapsulesDirty = false;
    m_predictedCapsules.clear();

    // Early exit if prediction is disabled
    if (m_predictionDirty) {
        ComputePredictedPoints();
    }

    // A solid predicted tail would draw over the gaps of a patterned line
    if (m_predictedPointsBuffer.size() >= 2 && m_activeBrush.pattern == StrokePattern::Solid) {
        CapsuleBuilder::BuildCapsuleInstances(
            m_predictedPointsBuffer, PackPremultipliedGpuColor(m_activeBrush.color), m_predictedCapsules);

        // Distance-attenuated alpha fading: confidence degrades with lookahead distance
        if (m_config.prediction.fadeEnable && !m_predictedCapsules.empty()) {

            float totalDist = 0.0f;
            for (const auto& cap : m_predictedCapsules) {
                float dx = cap.pointB.x - cap.pointA.x;
                float dy = cap.pointB.y - cap.pointA.y;
                totalDist += std::hypot(dx, dy);
            }

            // Compute the fade start distance and apply linear interpolation of alpha values along the predicted capsules
            const float fadeStart = std::max(0.0f, m_config.prediction.fadeStartMm);
            if (totalDist > fadeStart) {
                
                float fadeSpan = totalDist - fadeStart;
                float accumDist = 0.0f;
                for (auto& cap : m_predictedCapsules) {
                    float dx = cap.pointB.x - cap.pointA.x;
                    float dy = cap.pointB.y - cap.pointA.y;
                    float segLen = std::hypot(dx, dy);
                    float midDist = accumDist + 0.5f * segLen;
                    accumDist += segLen;

                    // Apply linear fade to the capsule's color based on its midpoint distance along the predicted path
                    if (midDist > fadeStart) {
                        
                        float t = std::clamp((midDist - fadeStart) / fadeSpan, 0.0f, 1.0f);
                        float fade = std::lerp(1.0f, m_config.prediction.fadeEndAlpha, t);
                        cap.colorRgba    = PackPremultipliedGpuColor(m_activeBrush.color, fade);
                        cap.colorRgbaEnd = cap.colorRgba;
                    }
                }
            }
        }
    }
}

// -----------------------------------------------------------------------------
// 3. MATHEMATICAL THICKNESS & MODELING
// -----------------------------------------------------------------------------

// Returns line thickness (mm) for a pressure. Tilt is not used here; it is routed to the brush composer.
float InkEngine::EvaluateTapWidth(float pressure) const noexcept {

    // Safety check: If pressure dynamics are disabled or the pressure value is negative
    if (!m_evalConfig.dynamics.usePressure || pressure < 0.0f) {
        return m_activeBrush.widthMm;
    }

    // Evaluate pressure dynamics to compute a normalized pressure fraction [0.0, 1.0] and scale the base width accordingly
    float p = StylusDynamics::CalibratePressure(pressure, m_evalConfig);
    float minFrac = std::min(m_evalConfig.dynamics.minWidthMultiplier, m_evalConfig.dynamics.maxWidthMultiplier);
    float maxFrac = std::max(m_evalConfig.dynamics.minWidthMultiplier, m_evalConfig.dynamics.maxWidthMultiplier);
    
    return m_activeBrush.widthMm * std::clamp(minFrac + p * (maxFrac - minFrac), minFrac, maxFrac);
}

// converts a physics-modeled result into a StrokePoint for rendering and capsule building. 
StrokePoint InkEngine::ToStrokePoint(const sm::Result& res) const {

    float tiltRad = (res.tilt >= 0.0f) ? res.tilt : 0.0f;
    float tiltX = 0.0f;
    float tiltY = 0.0f;
    // Convert polar tilt to Cartesian components if tilt is valid and orientation is defined
    if (tiltRad > 0.0f && res.orientation >= 0.0f) {
        tiltX = tiltRad * std::cos(res.orientation);
        tiltY = tiltRad * std::sin(res.orientation);
    }
    // Steady the tilt, starting from the last point's
    if (!m_liveModeledPoints.empty()) {
        const StrokePoint& last = m_liveModeledPoints.back();
        const float travelledMm = static_cast<float>(
            std::hypot(res.position.x - last.x, res.position.y - last.y));
        tiltX = StylusDynamics::SmoothTilt(last.tiltX, tiltX, travelledMm, m_zoomScale, m_evalConfig);
        tiltY = StylusDynamics::SmoothTilt(last.tiltY, tiltY, travelledMm, m_zoomScale, m_evalConfig);
    }

    float effectivePressure = (res.pressure >= 0.0f) ? res.pressure : kDefaultPressure;
    float dynamicWidth = EvaluateTapWidth(effectivePressure);

    // Tilting the pen widens the line, like shading with the side of a pencil
    const float tiltAmount = StylusDynamics::MeasureTilt(tiltX, tiltY, m_evalConfig).magnitude;
    dynamicWidth *= 1.0f + tiltAmount * (std::max(1.0f, m_evalConfig.dynamics.maxTiltWidthMultiplier) - 1.0f);

    return StrokePoint(res.position.x, res.position.y, dynamicWidth * 0.5f, effectivePressure, tiltX, tiltY,
                       res.time.Value() + (m_fedTimeSec - m_modelTimeSec)); // back to the pen's clock
}

// Basicaly all magic happens here
void InkEngine::ProcessPhysicsResults(const std::vector<sm::Result>& results) {
    // Early exit if there are no results to process
    if (results.empty()) return;

    // Process each physics result to update live modeled points, applying filtering and slope clamping
    for (const auto& res : results) {

        // 1. Calculate physical speed and heading directly on modeled trajectory
        float resSpeed = std::hypot(res.velocity.x, res.velocity.y);
        // 2. Time-based speed filter: the same response at any sample rate. Uneven event timestamps
        //    otherwise show up as speed swings, and so as alternating thick and thin.
        const double resTimeSec = res.time.Value();
        const float dt = std::max(0.0f, static_cast<float>(resTimeSec - m_lastModeledTimeSec));
        m_lastModeledTimeSec = resTimeSec;
        const float tauSec = m_evalConfig.dynamics.speedSmoothingMs * 0.001f;
        const float alpha = tauSec > 0.0f ? 1.0f - std::exp(-dt / tauSec) : 1.0f;
        m_modeledSpeedMmPerSec += alpha * (resSpeed - m_modeledSpeedMmPerSec);

        // 3. Compute angular heading change along modeled path
        if (!m_liveModeledPoints.empty()) {

            float dx = static_cast<float>(res.position.x - m_liveModeledPoints.back().x);
            float dy = static_cast<float>(res.position.y - m_liveModeledPoints.back().y);
            float ds = std::hypot(dx, dy);

            // Ignore micro-jitter below 0.03mm to prevent heading noise from affecting turn angle calculations
            if (ds > 0.03f) {

                // Compute heading in radians using atan2 to get the angle of the vector (dx, dy)
                float heading = std::atan2(dy, dx);
                if (m_hasHeading) {

                    float diff = std::abs(heading - m_lastHeadingRad);
                    constexpr float kPi = 3.14159265358979323846f;
                    constexpr float kTwoPi = 2.0f * kPi;
                    // Normalize the angular difference to the range [0, 2π] to handle wrap-around cases
                    while (diff > kPi) {

                        diff = std::abs(diff - kTwoPi);
                    }
                    m_currentTurnAngleRad = diff;
                } else {

                    m_currentTurnAngleRad = 0.0f;
                }
                m_lastHeadingRad = heading;
                m_hasHeading = true;
            }
        }

        StrokePoint pt = ToStrokePoint(res);
        pt.speed = m_modeledSpeedMmPerSec;

        // 3.5 Velocity thinning, smoothed over distance travelled
        if (m_evalConfig.dynamics.useVelocity) {
            const float stepDs = m_liveModeledPoints.empty()
                ? 0.0f
                : static_cast<float>(std::hypot(pt.x - m_liveModeledPoints.back().x,
                                                pt.y - m_liveModeledPoints.back().y));
            m_speedWidthFactor = StylusDynamics::SmoothSpeedWidth(
                m_speedWidthFactor, m_modeledSpeedMmPerSec, stepDs, m_zoomScale, m_evalConfig);
            pt.r *= m_speedWidthFactor;
        }

        // Filter out stationary duplicates (< 1e-4 mm)
        if (m_liveModeledPoints.empty() ||
            std::hypot(pt.x - m_liveModeledPoints.back().x, pt.y - m_liveModeledPoints.back().y) >= 1e-4) {

            m_liveModeledPoints.push_back(pt);
        } else {

            // Update radius/telemetry on stationary initial point
            m_liveModeledPoints.back() = pt;
        }
    }

    // Mark the live capsule cache as dirty to trigger a rebuild on next GPU request
    if (!m_liveModeledPoints.empty()) {
        m_capsulesDirty = true;
    }
}

// -----------------------------------------------------------------------------
// 4. CONFIGURATION MANAGEMENT
// -----------------------------------------------------------------------------

void InkEngine::BuildLiveWetCapsules(std::vector<CapsuleInstance>& outCapsules) const {
    outCapsules.clear();
    if (!m_isStrokeActive) {
        return;
    }

    const auto live = LiveCapsuleSpan();
    outCapsules.insert(outCapsules.end(), live.begin(), live.end());

    if (m_config.prediction.enable) {
        const auto predicted = PredictedCapsuleSpan();
        outCapsules.insert(outCapsules.end(), predicted.begin(), predicted.end());
    }
}

void InkEngine::ResetToWorldMmDefaults() {
    m_config.postProcessing.enableSimplification = false;
    m_config.postProcessing.simplificationToleranceMm = 0.015f;
    m_config.physics.minOutputRateHz = 180.0f;
    m_config.physics.endOfStrokeStoppingDistanceMm = 0.01f;
    UpdateEvalConfig();
    UpdatePhysicsParams();
}

void InkEngine::SetConfig(const InkingConfig& config) {
    m_config = config;
    UpdateEvalConfig();
    UpdatePhysicsParams();
}

// Caches zoom-scaled configuration parameters for tight loop evaluation
void InkEngine::UpdateEvalConfig() noexcept {
    m_evalConfig = m_config;
    m_evalConfig.dynamics.usePressure = m_config.dynamics.usePressure && m_activeBrush.usePressure;
    m_evalConfig.dynamics.useVelocity = m_config.dynamics.useVelocity && m_activeBrush.useVelocity;
    m_evalConfig.dynamics.useTilt     = m_config.dynamics.useTilt || m_activeBrush.useTilt;
}

// Updates the physics bridge with the current configuration parameters
void InkEngine::UpdatePhysicsParams() {
    if (m_physicsBridge) {
        m_physicsBridge->UpdateConfig(m_config);
    }
}

// -----------------------------------------------------------------------------
// 5. BRUSH ORCHESTRATOR
// -----------------------------------------------------------------------------

std::vector<Brush> InkEngine::GetBuiltInBrushPresets() {
    return BrushComposer::CreateFolioPresets();
}

Brush InkEngine::GetBrushPreset(BrushPreset preset) {
    return BrushComposer::GetPresetBrush(preset);
}

void InkEngine::BuildBrushCapsules(std::span<const StrokePoint> points,
                                     const Brush& brush,
                                     double currentTimeSec,
                                     std::vector<CapsuleInstance>& outInstances,
                                     double strokeEndTimeSec,
    std::vector<uint32_t>* coatEnds, const InkingConfig* tiltConfig) {
    BrushComposer::BuildBrushInstances(
        points, brush.color, brush.widthMm, brush, currentTimeSec, outInstances, strokeEndTimeSec, coatEnds, tiltConfig);
}

std::string InkEngine::SaveBrush(const Brush& brush) { return SerializeBrush(brush); }

std::optional<Brush> InkEngine::LoadBrush(std::string_view text) { return ParseBrush(text); }

namespace {

// The stroke as it looks long after the pen lifted: nothing left to drip, blink or wobble
std::vector<CapsuleInstance> SettledBrushCapsules(std::span<const StrokePoint> points,
                                                  const Brush& brush,
                                                  const InkingConfig* tiltConfig) {
    std::vector<CapsuleInstance> instances;
    if (points.empty()) return instances;
    const double ended = std::max(points.back().timestampSec, 1e-3);
    InkEngine::BuildBrushCapsules(points, brush, ended + 3600.0,
                                  instances, ended, nullptr, tiltConfig);
    std::erase_if(instances, [](const CapsuleInstance& c) {
        return (c.colorRgba >> 24) == 0 && (c.colorRgbaEnd >> 24) == 0;
    });
    return instances;
}

} // namespace

BoundingBox2D InkEngine::ComputeBrushBounds(std::span<const StrokePoint> points,
                                            const Brush& brush,
                                            const InkingConfig* tiltConfig) {
    BoundingBox2D box;
    bool first = true;
    for (const CapsuleInstance& c : SettledBrushCapsules(points, brush, tiltConfig)) {
        for (const auto& [p, r] : { std::pair{ c.pointA, c.radii.x }, std::pair{ c.pointB, c.radii.y } }) {
            const BoundingBox2D end(p.x - r, p.y - r, p.x + r, p.y + r);
            box = first ? end : BoundingBox2D(std::min(box.x0, end.x0), std::min(box.y0, end.y0),
                                              std::max(box.x1, end.x1), std::max(box.y1, end.y1));
            first = false;
        }
    }
    return box;
}

InkPath InkEngine::BuildBrushOutline(std::span<const StrokePoint> points,
                                     const Brush& brush,
                                     const InkingConfig* tiltConfig) {
    constexpr double kPi = 3.14159265358979323846;
    InkPath path;
    for (const CapsuleInstance& c : SettledBrushCapsules(points, brush, tiltConfig)) {
        const double ax = c.pointA.x, ay = c.pointA.y, bx = c.pointB.x, by = c.pointB.y;
        const double ra = c.radii.x, rb = c.radii.y;
        const double length = std::hypot(bx - ax, by - ay);
        // Every contour turns the same way, so overlapping pieces join instead of cancelling
        bool started = false;
        const auto arc = [&](double cx, double cy, double r, double from, double to) {
            const int full = std::clamp(static_cast<int>(2.0 * kPi * r / 0.3) + 8, 8, 48);
            const int steps = std::max(1, static_cast<int>(std::ceil(full * (to - from) / (2.0 * kPi))));
            for (int i = 0; i <= steps; ++i) {
                const double a = from + (to - from) * i / steps;
                const double x = cx + r * std::cos(a), y = cy + r * std::sin(a);
                if (started) path.lineTo(x, y);
                else path.moveTo(x, y);
                started = true;
            }
        };
        if (length <= std::abs(ra - rb) + 1e-6) { // one end swallows the other
            const bool a = ra >= rb;
            if (std::max(ra, rb) <= 0.0) continue;
            arc(a ? ax : bx, a ? ay : by, std::max(ra, rb), 0.0, 2.0 * kPi);
        } else {
            const double along = std::atan2(by - ay, bx - ax);
            const double side = std::acos(std::clamp((ra - rb) / length, -1.0, 1.0)); // tangent angle
            arc(bx, by, rb, along - side, along + side);
            arc(ax, ay, ra, along + side, along - side + 2.0 * kPi);
        }
        path.close();
    }
    return path;
}

BrushCoatSpec& InkEngine::AddBrushLayer(Brush& brush,
                                        std::string name,
                                        CoatRole role,
                                        float widthScale) {
    return BrushComposer::AddLayer(brush, std::move(name), role, widthScale);
}

BrushCoatSpec& InkEngine::SetBrushLayerNib(BrushCoatSpec& coat,
                                           NibShape shape,
                                           float aspectRatio,
                                           float angleRad,
                                           bool followPath,
                                           float roundness,
                                           std::string customId) {
    return BrushComposer::SetLayerNib(
        coat, shape, aspectRatio, angleRad, followPath, roundness, std::move(customId));
}

BrushCoatSpec& InkEngine::BindBrushSignal(BrushCoatSpec& coat,
                                          ModulatorSource source,
                                          ModulatorTarget target,
                                          ModulatorWaveform waveform,
                                          float bias,
                                          float amplitude,
                                          float frequency) {
    return BrushComposer::BindSignal(coat, source, target, waveform, bias, amplitude, frequency);
}

// -----------------------------------------------------------------------------
// 6. SHAPE RECOGNIZER
// -----------------------------------------------------------------------------

ShapeRecognitionResult InkEngine::RecognizeShape(const std::vector<StrokePoint>& points) const {
    return ShapeRecognizer::ClassifyAndFit(points, m_config);
}

ShapeRecognitionResult InkEngine::RecognizeShape(const std::vector<StrokePoint>& points,
                                                 const InkingConfig& config) {
    return ShapeRecognizer::ClassifyAndFit(points, config);
}

} // namespace Folio
