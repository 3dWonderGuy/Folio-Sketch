// Turns our pen samples and settings into the modeler's, and passes the results back.

#include "engine/physics/ink_physics_bridge.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include <ink_stroke_modeler/params.h>
#include <ink_stroke_modeler/stroke_modeler.h>

namespace Folio {

namespace sm = ink::stroke_model;

namespace {

// Our pen sample as the modeler's input. We keep tilt along x and y; the modeler wants how far
// the pen leans (0 upright to pi/2 flat) and which way (0 to 2 pi). The zoom turns mm on the page
// into mm on the screen.
sm::Input ToModelerInput(sm::Input::EventType type, const StylusInputPoint& pt, float zoom) {
  sm::Input input;
  input.event_type = type;
  input.position = {static_cast<float>(pt.x * zoom), static_cast<float>(pt.y * zoom)};
  input.time = sm::Time(pt.timestampSec);
  input.pressure = pt.pressure;

  // A mouse, or a pen without tilt, needs none of the trigonometry
  if (pt.tiltX == 0.0f && pt.tiltY == 0.0f) {
    input.tilt = 0.0f;
    input.orientation = 0.0f;
  } else {
    constexpr float kRightAngle = std::numbers::pi_v<float> / 2.0f;
    input.tilt = std::clamp(std::hypot(pt.tiltX, pt.tiltY), 0.0f, kRightAngle);
    // atan2 gives -pi to pi; negative angles are moved up by a full turn
    const float angle = std::atan2(pt.tiltY, pt.tiltX);
    input.orientation = angle < 0.0f ? angle + 2.0f * std::numbers::pi_v<float> : angle;
  }
  return input;
}

// The settings below are forced into the ranges the modeler accepts.

// The spring that pulls the line after the pen: stiffer follows closer, more drag is calmer
void SetSpring(const InkingConfig& config, sm::StrokeModelParams& params) {
  params.position_modeler_params.spring_mass_constant =
      std::max(1e-6f, config.physics.springMassConstant);
  params.position_modeler_params.drag_constant = std::max(1.0f, config.physics.dragConstant);
}

// Stops the spring from cutting inside tight loops, at the speeds where it would
void SetLoopMitigation(const InkingConfig& config, sm::StrokeModelParams& params) {
  auto& loop = params.position_modeler_params.loop_contraction_mitigation_params;
  loop.is_enabled = config.filters.enableLoopMitigation;
  if (!loop.is_enabled) return;

  loop.speed_lower_bound = std::max(0.0f, config.filters.loopSpeedLowerBound);
  loop.speed_upper_bound = std::max(loop.speed_lower_bound, config.filters.loopSpeedUpperBound);
  loop.interpolation_strength_at_speed_lower_bound =
      std::clamp(config.filters.loopStrengthAtLowerSpeed, 0.0f, 1.0f);
  // The modeler does not allow more strength at the higher speed than at the lower
  loop.interpolation_strength_at_speed_upper_bound =
      std::clamp(config.filters.loopStrengthAtUpperSpeed, 0.0f,
                 loop.interpolation_strength_at_speed_lower_bound);
  loop.min_speed_sampling_window =
      sm::Duration(std::max(0.0f, config.filters.loopMinSpeedWindowSec));
}

// Steadies a shaky hand or a noisy digitizer while the pen moves slowly
void SetWobbleFilter(const InkingConfig& config, sm::StrokeModelParams& params) {
  auto& wobble = params.wobble_smoother_params;
  wobble.is_enabled = config.filters.enableWobble;
  wobble.timeout = sm::Duration(std::max(0.0f, config.filters.wobbleTimeoutSec));
  wobble.speed_floor = std::max(0.0f, config.filters.wobbleSpeedFloor);
  wobble.speed_ceiling = std::max(wobble.speed_floor, config.filters.wobbleSpeedCeiling);
}

// How many points the modeler adds between samples, and how it catches up at pen up
void SetSampling(const InkingConfig& config, sm::StrokeModelParams& params) {
  auto& sampling = params.sampling_params;
  sampling.min_output_rate = std::max(10.0, static_cast<double>(config.physics.minOutputRateHz));
  sampling.end_of_stroke_stopping_distance =
      std::max(0.0001f, config.physics.endOfStrokeStoppingDistanceMm);
  sampling.end_of_stroke_max_iterations =
      std::clamp(config.physics.endOfStrokeMaxIterations, 1, 1000);
  // Extra points on sharp bends. -1 turns it off.
  sampling.max_estimated_angle_to_traverse_per_input =
      config.physics.enableAngleUpsampling
          ? std::clamp(static_cast<double>(config.physics.maxEstimatedAngleRad), 0.005, 3.10)
          : -1.0;
}

// The guess ahead of the pen: none, a Kalman filter, or with durationMs 0 only the catching up
void SetPrediction(const InkingConfig& config, sm::StrokeModelParams& params) {
  if (!config.prediction.enable) {
    params.prediction_params = sm::DisabledPredictorParams{};
    return;
  }
  if (config.prediction.durationMs <= 0.0f) {
    params.prediction_params = sm::StrokeEndPredictorParams{};
    return;
  }

  sm::KalmanPredictorParams kalman;
  kalman.process_noise = static_cast<double>(config.prediction.processNoise);
  kalman.measurement_noise = static_cast<double>(config.prediction.measurementNoise);
  kalman.min_stable_iteration = std::max(1, config.prediction.minStableIteration);
  kalman.max_time_samples = 20;  // Recent samples used to judge the sample rate
  kalman.min_catchup_velocity = config.prediction.minCatchupVelocity;
  kalman.acceleration_weight = config.prediction.accelerationWeight;
  kalman.jerk_weight = config.prediction.jerkWeight;
  kalman.prediction_interval =
      sm::Duration(std::max(0.001f, config.prediction.durationMs * 0.001f));

  // How sure the filter is, which decides how much of the guess is returned
  auto& confidence = kalman.confidence_params;
  confidence.desired_number_of_samples = 20;  // Full trust needs this many samples
  confidence.max_estimation_distance = 1.5f;  // Less trust the further it misses the pen, mm
  confidence.min_travel_speed = std::max(1.0f, config.prediction.minSpeedMmPerSec * 0.1f);
  confidence.max_travel_speed = 25.0f;              // Full trust from this speed, mm/s
  confidence.max_linear_deviation = 5.0f;           // Less trust the further the guess bends, mm
  confidence.baseline_linearity_confidence = 0.5f;  // Trust left for a fully bent guess
  params.prediction_params = kalman;
}

// The other way: the modeler's results from mm on the screen to mm on the page
void ToPage(float zoom, std::vector<sm::Result>& results) {
  for (sm::Result& r : results) {
    r.position = r.position / zoom;
    r.velocity = r.velocity / zoom;
    r.acceleration = r.acceleration / zoom;
  }
}

// Runs one sample through the modeler
bool Update(sm::StrokeModeler& modeler, sm::Input::EventType type, const StylusInputPoint& pt,
            float zoom, std::vector<sm::Result>& outResults) {
  outResults.clear();
  const bool isDone = modeler.Update(ToModelerInput(type, pt, zoom), outResults).ok();
  ToPage(zoom, outResults);
  return isDone;
}

}  // namespace

// The modeler cannot be used until UpdateConfig has given it settings.
InkPhysicsBridge::InkPhysicsBridge() : m_modeler(std::make_unique<sm::StrokeModeler>()) {}

InkPhysicsBridge::~InkPhysicsBridge() = default;

// Fills in the modeler's settings, one group per function above.
void InkPhysicsBridge::UpdateConfig(const InkingConfig& config) {
  sm::StrokeModelParams params;
  SetSpring(config, params);
  SetLoopMitigation(config, params);
  // Which point of the line a sample's pressure and tilt are taken from. Loop mitigation needs it.
  params.stylus_state_modeler_params.use_stroke_normal_projection =
      config.physics.useStrokeNormalProjection || config.filters.enableLoopMitigation;
  SetWobbleFilter(config, params);
  SetSampling(config, params);
  SetPrediction(config, params);

  // Reset with settings applies them
  if (!m_modeler->Reset(params).ok()) {
    // Refused. The prediction has the most settings to get wrong, so try without it.
    params.prediction_params = sm::StrokeEndPredictorParams{};
    (void)m_modeler->Reset(params);
  }
}

// Fails only before the first UpdateConfig, and then there is nothing to forget
void InkPhysicsBridge::Reset(float zoom) {
  m_zoom = zoom;
  (void)m_modeler->Reset();
}

// Down, move and up differ only in the event type.
bool InkPhysicsBridge::ProcessTouchDown(const StylusInputPoint& pt,
                                        std::vector<sm::Result>& outResults) {
  return Update(*m_modeler, sm::Input::EventType::kDown, pt, m_zoom, outResults);
}

bool InkPhysicsBridge::ProcessMotion(const StylusInputPoint& pt,
                                     std::vector<sm::Result>& outResults) {
  return Update(*m_modeler, sm::Input::EventType::kMove, pt, m_zoom, outResults);
}

bool InkPhysicsBridge::ProcessTouchUp(const StylusInputPoint& pt,
                                      std::vector<sm::Result>& outResults) {
  return Update(*m_modeler, sm::Input::EventType::kUp, pt, m_zoom, outResults);
}

// The modeler works on a copy of its state, so asking does not disturb the stroke.
bool InkPhysicsBridge::Predict(std::vector<sm::Result>& outPredictions) {
  outPredictions.clear();
  const bool isDone = m_modeler->Predict(outPredictions).ok();
  ToPage(m_zoom, outPredictions);
  return isDone && !outPredictions.empty();
}

}  // namespace Folio
