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

bool InkEngine::ToModelSample(const StylusInputPoint& pt, StylusInputPoint& out) {
  // A pen that stops mid-stroke lets the modeler's spring carry the tip back onto it, and leaving
  // again from there draws a hook. So the modeler only sees the first few milliseconds of a pause.
  constexpr double kEventsStoppedSec =
      0.02;  // A longer silence: the pen sent nothing while resting
  constexpr double kResumeStepSec = 0.004;

  const double limit = m_config.physics.restTimeLimitMs * 0.001;
  const double nowSec = pt.timestampSec;
  double step = std::max(0.0, nowSec - m_fedTimeSec);  // How far to advance the modeler's clock
  bool feed = true;

  if (limit > 0.0) {
    if (std::hypot(pt.x - m_restX, pt.y - m_restY) < m_config.physics.restRadiusMm) {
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
  out = StylusInputPoint{{pt.x, pt.y}, pt.pressure, m_modelTimeSec, 0.0f, pt.tiltX, pt.tiltY};
  return feed;
}

void InkEngine::ProcessPhysicsResults(const std::vector<sm::Result>& results) {
  for (const sm::Result& res : results) {
    UpdateSpeed(res);
    UpdateTurnAngle(res);

    // Position, pressure, tilt and the width they give
    StrokePoint pt = ToStrokePoint(res);
    pt.speed = m_modeledSpeedMmPerSec;

    // Fast parts of a stroke get thinner
    if (m_evalConfig.dynamics.useVelocity) {
      const float travelledMm =
          m_liveModeledPoints.empty()
              ? 0.0f
              : static_cast<float>(std::hypot(pt.x - m_liveModeledPoints.back().x,
                                              pt.y - m_liveModeledPoints.back().y));
      m_speedWidthFactor = StylusDynamics::SmoothSpeedWidth(
          m_speedWidthFactor, m_modeledSpeedMmPerSec, travelledMm, m_zoomScale, m_evalConfig);
      pt.r *= m_speedWidthFactor;
    }

    // A point on top of the last one replaces it, so the newest width and pen data are kept
    if (m_liveModeledPoints.empty() || std::hypot(pt.x - m_liveModeledPoints.back().x,
                                                  pt.y - m_liveModeledPoints.back().y) >= 1e-4) {
      m_liveModeledPoints.push_back(pt);
    } else {
      m_liveModeledPoints.back() = pt;
    }
  }

  // There is new ink to draw
  if (!results.empty() && !m_liveModeledPoints.empty()) m_capsulesDirty = true;
}

// Smoothed over time, so the result does not depend on how often the pen reports. Uneven event
// times would otherwise show up as speed swings, and so as thick and thin patches.
void InkEngine::UpdateSpeed(const sm::Result& res) {
  const float speed = std::hypot(res.velocity.x, res.velocity.y);
  const double timeSec = res.time.Value();
  const float dt = std::max(0.0f, static_cast<float>(timeSec - m_lastModeledTimeSec));
  m_lastModeledTimeSec = timeSec;

  const float tauSec = m_evalConfig.dynamics.speedSmoothingMs * 0.001f;
  // How far to move toward the new speed. With smoothing off, all the way.
  const float share = tauSec > 0.0f ? 1.0f - std::exp(-dt / tauSec) : 1.0f;
  m_modeledSpeedMmPerSec += share * (speed - m_modeledSpeedMmPerSec);
}

// Call before the point is added: it compares it with the last one.
void InkEngine::UpdateTurnAngle(const sm::Result& res) {
  if (m_liveModeledPoints.empty()) return;
  const float dx = static_cast<float>(res.position.x - m_liveModeledPoints.back().x);
  const float dy = static_cast<float>(res.position.y - m_liveModeledPoints.back().y);
  if (std::hypot(dx, dy) <= 0.03f) return;  // Too short a step to tell a direction from jitter

  const float heading = std::atan2(dy, dx);
  float turn = m_hasHeading ? std::abs(heading - m_lastHeadingRad) : 0.0f;
  // The shorter way round the circle
  constexpr float kPi = std::numbers::pi_v<float>;
  while (turn > kPi) turn = std::abs(turn - 2.0f * kPi);

  m_currentTurnAngleRad = turn;
  m_lastHeadingRad = heading;
  m_hasHeading = true;
}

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
  float width = WidthForPressure(pressure);

  // Tilting the pen widens the line, like shading with the side of a pencil
  const float tiltAmount = StylusDynamics::MeasureTilt(tiltX, tiltY, m_evalConfig).magnitude;
  const float widest = std::max(1.0f, m_evalConfig.dynamics.maxTiltWidthMultiplier);
  width *= 1.0f + tiltAmount * (widest - 1.0f);

  const double penTimeSec = res.time.Value() + (m_fedTimeSec - m_modelTimeSec);  // Pen's clock
  // The point carries half the width, as a radius
  return StrokePoint(res.position.x, res.position.y, width * 0.5f, pressure, tiltX, tiltY,
                     penTimeSec);
}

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
