// From a pen sample to a point of ink.
//
//   ToModelSample          what the modeler gets to see (a resting pen is held back)
//   Google's modeler       smooths the position and adds points in between
//   ProcessPhysicsResults  gives every new point its speed and width, and keeps it
//
// Part of InkEngine; see ink_engine.cpp for the other files.

#include "engine/ink_engine.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include <ink_stroke_modeler/stroke_modeler.h>

#include "engine/stylus_dynamics.hpp"

namespace Folio {

namespace sm = ink::stroke_model;

namespace {

// Makes the first part of a line thin. At its tip it keeps `tipRatio` of its width.
// `dotShare` is how much a line that is still short counts as a dot, which is not thinned: 1 for a
// finished line, 0 for one that is expected to grow.
void ThinFirstPart(std::vector<StrokePoint>& points, double lengthMm, float tipRatio,
                   float dotShare) {
  if (points.empty() || lengthMm <= 0.0) return;

  const auto stepMm = [&](size_t i) {
    return std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
  };
  double lineMm = 0.0;  // No further than needed
  for (size_t i = 1; i < points.size() && lineMm < lengthMm; ++i) lineMm += stepMm(i);
  // A line shorter than the thin part gets less of it, as far as it counts as a dot
  const double missing = 1.0 - std::min(1.0, lineMm / lengthMm);
  const double strength = (1.0 - dotShare * missing) * (1.0 - std::clamp(tipRatio, 0.0f, 1.0f));

  double travelled = 0.0;
  for (size_t i = 0; i < points.size(); ++i) {
    if (i > 0) travelled += stepMm(i);
    if (travelled >= lengthMm) break;
    // From 1 at the tip to 0: quickly at first, then gently into the full width
    const double left = 1.0 - travelled / lengthMm;
    points[i].r *= static_cast<float>(1.0 - strength * left * left);
  }
}

}  // namespace

// Stops the modeler's clock while the pen rests, so that a pause does not draw a hook.
bool InkEngine::ToModelSample(const StylusInputPoint& pt, StylusInputPoint& out) {
  // A pen that stops mid-stroke lets the modeler's spring carry the tip back onto it, and leaving
  // again from there draws a hook. So the modeler only sees the first few milliseconds of a pause.
  // A gap longer than this means the pen sent nothing at all while it rested
  constexpr double kEventsStoppedSec = 0.02;
  // The least time the modeler gets to move on when the pen starts again after such a gap
  constexpr double kResumeStepSec = 0.004;

  // The modeler runs on its own clock (m_modelTimeSec), which skips most of a pause. m_fedTimeSec
  // is the pen time of the last sample it was given.
  const double limit = m_config.physics.restTimeLimitMs * 0.001;
  const double nowSec = pt.timestampSec;
  double step = std::max(0.0, nowSec - m_fedTimeSec);  // How far to advance the modeler's clock
  bool feed = true;

  // A limit of 0 turns this off: every sample is passed on with its real timing
  if (limit > 0.0) {
    // On the screen: zoomed in, a normal movement is tiny on the page, but it is no rest
    if (std::hypot(pt.x - m_restX, pt.y - m_restY) * m_zoomScale < m_config.physics.restRadiusMm) {
      // Still resting: pass on only what is left of the allowance
      step = std::clamp(limit - m_restUsedSec, 0.0, step);
      feed = step > 1e-6;
      m_restUsedSec += step;
    } else {
      // Moving again
      if (step > kEventsStoppedSec) step = std::max(limit - m_restUsedSec, kResumeStepSec);
      m_restUsedSec = 0.0;
      m_restX = pt.x;
      m_restY = pt.y;
    }
  }

  // A sample that is not fed leaves both clocks alone
  if (feed) {
    m_fedTimeSec = nowSec;
    m_modelTimeSec += step;
  }
  // The same sample, stamped with the modeler's clock
  out = StylusInputPoint{{pt.x, pt.y}, pt.pressure, m_modelTimeSec, 0.0f, pt.tiltX, pt.tiltY};
  return feed;
}

// Turns the modeler's output into the line: speed, turn, width, then the point is added.
void InkEngine::ProcessPhysicsResults(const std::vector<sm::Result>& results) {
  // One pen sample can give several points: the modeler fills in between them
  for (const sm::Result& res : results) {
    // Both compare with the previous point, so they run before this one is stored
    UpdateSpeed(res);
    UpdateTurnAngle(res);

    // Position, pressure, tilt and the width they give
    StrokePoint pt = ToStrokePoint(res);
    pt.speed = m_modeledSpeedMmPerSec;

    // Fast parts of a stroke get thinner
    if (m_evalConfig.dynamics.useVelocity) {
      // How far the line moved since the last point. The width eases by distance, not by time.
      const float travelledMm =
          m_liveModeledPoints.empty()
              ? 0.0f
              : static_cast<float>(std::hypot(pt.x - m_liveModeledPoints.back().x,
                                              pt.y - m_liveModeledPoints.back().y));
      // 1.0 is full width; a fast pen brings it below that
      m_speedWidthFactor = StylusDynamics::SmoothSpeedWidth(
          m_speedWidthFactor, m_modeledSpeedMmPerSec, travelledMm, m_zoomScale, m_evalConfig);
      pt.r *= m_speedWidthFactor;
    }

    SpreadZoomedWidth(pt);
    m_fullRadiusMm = pt.r;

    // A point on top of the last one replaces it, so the newest width and pen data are kept
    if (m_liveModeledPoints.empty() || std::hypot(pt.x - m_liveModeledPoints.back().x,
                                                  pt.y - m_liveModeledPoints.back().y) >= 1e-4) {
      m_liveModeledPoints.push_back(pt);
    } else {
      m_liveModeledPoints.back() = pt;
    }
    if (m_isStarting) UpdateThinStart();
  }

  // There is new ink to draw
  if (!results.empty() && !m_liveModeledPoints.empty()) m_capsulesDirty = true;
}

// Zoomed in, moves the width from that of the last point toward the new one along the way.
void InkEngine::SpreadZoomedWidth(StrokePoint& pt) const noexcept {
  // The share grows from 0 at a zoom of 1, so that zooming in never changes the feel at once
  const float share = std::max(0.0f, 1.0f - 1.0f / m_zoomScale);
  const float distance = m_evalConfig.dynamics.zoomedWidthSmoothing * m_activeBrush.widthMm * share;
  if (distance <= 0.0f || m_liveModeledPoints.empty()) return;

  const StrokePoint& last = m_liveModeledPoints.back();
  const float travelled = static_cast<float>(std::hypot(pt.x - last.x, pt.y - last.y));
  pt.r = m_fullRadiusMm + (1.0f - std::exp(-travelled / distance)) * (pt.r - m_fullRadiusMm);
}

// Keeps the start of the live line thin. How fast the pen landed is only known after a few samples,
// so until then this changes the points that are already there. Call it after every new point,
// while m_isStarting.
void InkEngine::UpdateThinStart() {
  constexpr double kLandingSec = 0.012;     // The landing speed is measured in this time
  constexpr double kLeastTimeSec = 0.0015;  // Two samples closer than this give no useful speed

  // The newest point is a new one, or it took the place of the last
  m_startFullRadiiMm.resize(m_liveModeledPoints.size(), m_liveModeledPoints.front().r);
  m_startFullRadiiMm.back() = m_fullRadiusMm;

  const StylusInputPoint& down = m_activeStrokePoints.front();
  const StylusInputPoint& now = m_activeStrokePoints.back();
  const double sinceDownSec = now.timestampSec - down.timestampSec;
  const double wayMm = std::hypot(now.x - down.x, now.y - down.y);
  if (sinceDownSec > kLeastTimeSec && sinceDownSec <= kLandingSec) {
    m_landingSpeed = std::max(m_landingSpeed, static_cast<float>(wayMm / sinceDownSec));
  }

  for (size_t i = 0; i < m_liveModeledPoints.size(); ++i) {
    m_liveModeledPoints[i].r = m_startFullRadiiMm[i];
  }
  ThinStart(m_liveModeledPoints, m_dotShare);
  m_validLiveSegments = 0;  // Points that were drawn already have changed

  // Once a point beyond the thin part has its full width, nothing changes any more
  const bool isFull = m_liveModeledPoints.back().r >= m_fullRadiusMm;
  if (sinceDownSec > kLandingSec && isFull && m_liveModeledPoints.size() > 1) m_isStarting = false;
}

// A line starts thin right away, so a pen that only touches the page leaves a tiny mark. If it stays
// there, a dot is what the user wants, and the mark grows into one.
void InkEngine::GrowRestingDot(double nowSec) noexcept {
  constexpr double kRestSec = 0.1;  // Shorter than this is only the start of a letter
  constexpr double kGrowSec = 0.1;  // From thin to the full dot
  constexpr double kStaysMm = 0.3;  // On the screen: further away, the pen is writing

  if (!m_isStrokeActive || m_isSnapped || !m_isStarting) return;
  const StylusInputPoint& down = m_activeStrokePoints.front();
  const StylusInputPoint& pen = m_activeStrokePoints.back();
  if (std::hypot(pen.x - down.x, pen.y - down.y) * m_zoomScale > kStaysMm) return;

  const double restedSec = nowSec - down.timestampSec;
  const float share = static_cast<float>(std::clamp((restedSec - kRestSec) / kGrowSec, 0.0, 1.0));
  if (share <= m_dotShare) return;  // A dot does not shrink again because the pen moves on
  m_dotShare = share;
  UpdateThinStart();
  m_capsulesDirty = true;
}

// Thins the start of a line that has its full width everywhere.
void InkEngine::ThinStart(std::vector<StrokePoint>& points, float dotShare) const {
  const auto& dynamics = m_evalConfig.dynamics;
  if (!dynamics.usePressure) return;
  const double lengthMm = std::max(0.0f, dynamics.startTaperWidths) * m_activeBrush.widthMm +
                          std::max(0.0f, dynamics.startTaperMs) * 0.001 * m_landingSpeed;
  ThinFirstPart(points, lengthMm, dynamics.startTaperMinRatio, dotShare);
}

// The same at the other end, for a brush that asks for it.
void InkEngine::SharpenEnd(std::vector<StrokePoint>& points) const {
  const double lengthMm = std::max(0.0f, m_activeBrush.endPointWidths) * m_activeBrush.widthMm;
  std::reverse(points.begin(), points.end());
  ThinFirstPart(points, lengthMm, m_evalConfig.dynamics.startTaperMinRatio, 1.0f);
  std::reverse(points.begin(), points.end());
}

// Smoothed over time, so the result does not depend on how often the pen reports. Uneven event
// times would otherwise show up as speed swings, and so as thick and thin patches.
void InkEngine::UpdateSpeed(const sm::Result& res) {
  // The modeler gives a velocity with x and y parts; the speed is its length (mm/s)
  const float speed = std::hypot(res.velocity.x, res.velocity.y);
  const double timeSec = res.time.Value();
  // Seconds since the previous point, never negative
  const float dt = std::max(0.0f, static_cast<float>(timeSec - m_lastModeledTimeSec));
  m_lastModeledTimeSec = timeSec;

  const float tauSec = m_evalConfig.dynamics.speedSmoothingMs * 0.001f;
  // How far to move toward the new speed. With smoothing off, all the way.
  const float share = tauSec > 0.0f ? 1.0f - std::exp(-dt / tauSec) : 1.0f;
  // Move that share of the way from the old speed to the new one
  m_modeledSpeedMmPerSec += share * (speed - m_modeledSpeedMmPerSec);
}

// Call before the point is added: it compares it with the last one.
void InkEngine::UpdateTurnAngle(const sm::Result& res) {
  if (m_liveModeledPoints.empty()) return;
  const float dx = static_cast<float>(res.position.x - m_liveModeledPoints.back().x);
  const float dy = static_cast<float>(res.position.y - m_liveModeledPoints.back().y);
  // Too short a step on the screen to tell a direction from jitter
  if (std::hypot(dx, dy) * m_zoomScale <= 0.03f) return;

  // Direction of this step, in radians
  const float heading = std::atan2(dy, dx);
  float turn = m_hasHeading ? std::abs(heading - m_lastHeadingRad) : 0.0f;
  // The shorter way round the circle
  constexpr float kPi = std::numbers::pi_v<float>;
  while (turn > kPi) turn = std::abs(turn - 2.0f * kPi);

  // Kept for the prediction, which is switched off on sharp turns
  m_currentTurnAngleRad = turn;
  m_lastHeadingRad = heading;
  m_hasHeading = true;
}

// One modeler point as ink. Also used for predicted points, so both get their width the same way.
StrokePoint InkEngine::ToStrokePoint(const sm::Result& res) const {
  // The modeler gives tilt as one angle and a direction; we keep it along x and y
  float tiltX = 0.0f;
  float tiltY = 0.0f;
  if (res.tilt > 0.0f && res.orientation >= 0.0f) {
    tiltX = res.tilt * std::cos(res.orientation);
    tiltY = res.tilt * std::sin(res.orientation);
  }
  // Steady the tilt, starting from the last point's
  if (!m_liveModeledPoints.empty()) {
    const StrokePoint& last = m_liveModeledPoints.back();
    const float travelledMm =
        static_cast<float>(std::hypot(res.position.x - last.x, res.position.y - last.y));
    tiltX = StylusDynamics::SmoothTilt(last.tiltX, tiltX, travelledMm, m_zoomScale, m_evalConfig);
    tiltY = StylusDynamics::SmoothTilt(last.tiltY, tiltY, travelledMm, m_zoomScale, m_evalConfig);
  }

  const float pressure = res.pressure >= 0.0f ? res.pressure : kDefaultPressure;
  // Full width in mm, from pressure first
  float width = WidthForPressure(pressure);

  // Tilting the pen widens the line, like shading with the side of a pencil
  // 0 upright, 1 fully tilted
  const float tiltAmount = StylusDynamics::MeasureTilt(tiltX, tiltY, m_evalConfig).magnitude;
  const float widest = std::max(1.0f, m_evalConfig.dynamics.maxTiltWidthMultiplier);
  width *= 1.0f + tiltAmount * (widest - 1.0f);

  const double penTimeSec = res.time.Value() + (m_fedTimeSec - m_modelTimeSec);  // Pen's clock
  // The point carries half the width, as a radius
  return StrokePoint(res.position.x, res.position.y, width * 0.5f, pressure, tiltX, tiltY,
                     penTimeSec);
}

// Between minWidthMultiplier and maxWidthMultiplier times the brush width.
float InkEngine::WidthForPressure(float pressure) const noexcept {
  const auto& dynamics = m_evalConfig.dynamics;
  // Without pressure the line is simply the brush width
  if (!dynamics.usePressure || pressure < 0.0f) return m_activeBrush.widthMm;

  // Pressure picks a width between the thinnest and the thickest the settings allow
  const float share = StylusDynamics::CalibratePressure(pressure, m_evalConfig);
  const float thin = std::min(dynamics.minWidthMultiplier, dynamics.maxWidthMultiplier);
  const float thick = std::max(dynamics.minWidthMultiplier, dynamics.maxWidthMultiplier);
  return m_activeBrush.widthMm * std::clamp(thin + share * (thick - thin), thin, thick);
}

}  // namespace Folio
