// Turns what the pen reports (pressure, tilt, speed) into numbers the width is made from.
//
// InkEngine calls these for every point of a stroke. The settings they read are in
// core/ink_config.hpp.

#ifndef FOLIO_ENGINE_STYLUS_DYNAMICS_HPP_
#define FOLIO_ENGINE_STYLUS_DYNAMICS_HPP_

#include <algorithm>
#include <cmath>

#include "core/ink_config.hpp"
#include "core/ink_stroke_data.hpp"

namespace Folio {

// How much the pen leans, and which way.
struct StylusTiltSignal {
  float magnitude = 0.0f;   // 0 = upright or tilt off, 1 = at tiltMaxAngleRad or beyond
  float azimuthRad = 0.0f;  // The direction it leans, radians
};

// Stateless: every function works only from its arguments.
class StylusDynamics {
 private:
  // Used by tilt smoothing and speed thinning, so neither changes the width abruptly.
  //
  // Returns value moved part of the way to target, further the more the pen has travelled: after
  // `distance` about two thirds of the gap is closed. travelled and distance share one unit.
  // Example: value 0.60, target 0.80, travelled 1, distance 3 gives 0.657.
  [[nodiscard]] static float MoveGraduallyToward(float value, float target, float travelled,
                                                 float distance) noexcept {
    const float share = 1.0f - std::exp(-travelled / std::max(0.01f, distance));
    return value + share * (target - value);
  }

  // Used by tilt (how width grows as the pen leans) and speed thinning (how width shrinks as the
  // pen speeds up). Pressure does not use it: it has its own gamma curve.
  //
  // Bends 0 to 1 into an S shape with a gentle start and end: 0.25 gives 0.16, 0.5 stays 0.5,
  // 0.75 gives 0.84. t outside 0 to 1 is clamped.
  [[nodiscard]] static float SoftenStartAndEnd(float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
  }

  // Speed thinning, step one: the width factor this speed asks for, without smoothing. 1 up to the
  // dead zone speed, falling to velocityMinWidthRatio at the maximum speed.
  [[nodiscard]] static float TargetSpeedWidth(float screenSpeed,
                                              const InkingConfig& config) noexcept {
    const auto& dynamics = config.dynamics;
    if (!dynamics.useVelocity) return 1.0f;

    const float start = dynamics.velocityDeadzoneSpeed;
    const float range = std::max(1.0f, dynamics.velocityThinningMaxSpeed - start);
    const float thinnest = std::clamp(dynamics.velocityMinWidthRatio, 0.05f, 1.0f);
    return 1.0f - (1.0f - thinnest) * SoftenStartAndEnd((screenSpeed - start) / range);
  }

 public:
  // The pressure after calibration, 0 to 1: nothing below the dead zone, full from the saturation
  // point, and the gamma curve in between.
  [[nodiscard]] static float CalibratePressure(float rawPressure,
                                               const InkingConfig& config) noexcept {
    const auto& calibration = config.calibration;
    if (std::isnan(rawPressure)) {
      return calibration.enablePressureCurve ? 0.0f : kDefaultPressure;
    }
    if (!calibration.enablePressureCurve) return std::clamp(rawPressure, 0.0f, 1.0f);

    if (rawPressure <= calibration.pressureDeadzoneMin) return 0.0f;
    if (rawPressure >= calibration.pressureSaturationMax) return 1.0f;

    const float range = calibration.pressureSaturationMax - calibration.pressureDeadzoneMin;
    if (range <= 1e-6f) return 1.0f;  // The two limits meet: nothing to divide by

    const float linear =
        std::clamp((rawPressure - calibration.pressureDeadzoneMin) / range, 0.0f, 1.0f);
    const float gamma = calibration.pressureGamma;
    if (gamma <= 0.0f || gamma == 1.0f) return linear;
    return std::clamp(std::pow(linear, gamma), 0.0f, 1.0f);
  }

  // The lean of the pen from its tilt along x and y, radians. All zero when tilt is switched off
  // or the pen is within the dead zone.
  [[nodiscard]] static StylusTiltSignal MeasureTilt(float tiltX, float tiltY,
                                                    const InkingConfig& config) noexcept {
    const auto& dynamics = config.dynamics;
    StylusTiltSignal signal;
    if (!dynamics.useTilt) return signal;

    const float angle = std::hypot(tiltX, tiltY);
    if (angle == 0.0f || angle <= dynamics.tiltDeadzoneRad) return signal;

    signal.azimuthRad = std::atan2(tiltY, tiltX);

    const float range = dynamics.tiltMaxAngleRad - dynamics.tiltDeadzoneRad;
    if (angle >= dynamics.tiltMaxAngleRad || range <= 1e-5f) {
      signal.magnitude = 1.0f;
      return signal;
    }
    signal.magnitude = SoftenStartAndEnd((angle - dynamics.tiltDeadzoneRad) / range);
    return signal;
  }

  // Speed thinning, step two: returns the width factor to use for the next point (1 = full width),
  // given the last one and how far the pen has travelled since.
  //
  // It moves from widthFactor toward TargetSpeedWidth over distance: quickly when getting thinner,
  // slowly when getting wider, so slowing down at a corner leaves no blob. A pen that does not
  // move changes nothing.
  [[nodiscard]] static float SmoothSpeedWidth(float widthFactor, float speedMmPerSec,
                                              float travelledMm, float zoomScale,
                                              const InkingConfig& config) noexcept {
    const float target = TargetSpeedWidth(speedMmPerSec * zoomScale, config);
    const float distance = target < widthFactor ? config.dynamics.thinningDistanceMm
                                                : config.dynamics.recoveryDistanceMm;
    return MoveGraduallyToward(widthFactor, target, travelledMm * zoomScale, distance);
  }

  // Tilt smoothing. Returns the tilt to use for the next point, given the one used for the last
  // point, what the pen reports now, and how far the pen has travelled since. Call it once for
  // tiltX and once for tiltY.
  //
  // Like speed thinning, it moves over distance, so a jittery reading barely shows. A pen that does
  // not move changes nothing. A smoothing distance of 0 returns the reading unchanged.
  [[nodiscard]] static float SmoothTilt(float tilt, float reading, float travelledMm,
                                        float zoomScale, const InkingConfig& config) noexcept {
    const float distance = config.dynamics.tiltSmoothingDistanceMm;
    if (distance <= 0.0f) return reading;
    return MoveGraduallyToward(tilt, reading, travelledMm * zoomScale, distance);
  }
};

}  // namespace Folio

#endif  // FOLIO_ENGINE_STYLUS_DYNAMICS_HPP_
