// The Google Ink Stroke Modeler: how pen samples become the centerline of the ink, and the
// prediction ahead of the pen.
//
// Every explanation ends with the setting it changes in InkingConfig and, after the arrow, what
// that sets in the modeler (ink_stroke_modeler/params.h). Without an arrow, Folio does it itself.

#include <imgui.h>

#include "inspector/tabs/tab.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

void ShowSimulatedLatency(float& latencyMs) {
  Slider("Simulated Latency", latencyMs, 0.0f, 250.0f, "%.0f ms",
         "Holds every pen sample back for this long before the ink engine gets it, to feel how "
         "prediction and smoothing cope with a slower screen or pen.\n\n"
         "Only in this inspector, not a library setting.");
  if (latencyMs > 0.0f && ImGui::Button("Reset##latency")) latencyMs = 0.0f;
}

void ShowPenContact(InputSettings& s) {
  Slider("Join lifts up to", s.joinLiftsMs, 0.0f, 200.0f, "%.0f ms",
         "A light hand lets the pen lose contact for a moment, which would cut the stroke. If the "
         "pen is back within this time, the stroke goes on. Too high = quick separate strokes get "
         "joined. 0 = off.\n\nOnly in this inspector, not a library setting.");
}

bool ShowSpring(Folio::InkingConfig& s) {
  auto& p = s.physics;
  bool changed = false;
  changed |= Slider(
      "spring_mass_constant (m/k)", p.springMassConstant, 0.00005f, 0.005f, "%.5f",
      "The ink tip is a weight pulled along by a spring tied to the pen. This is its mass divided "
      "by the spring's stiffness. Lower = stiff: the ink stays close to the pen and keeps its "
      "shake. Higher = loose: smoother, but it lags and cuts corners.\n\n"
      "physics.springMassConstant -> spring_mass_constant",
      ImGuiSliderFlags_Logarithmic);
  changed |= Slider(
      "drag_constant (gamma)", p.dragConstant, 10.0f, 300.0f, "%.1f",
      "Friction that slows the weight down. Higher = it settles without swinging past sharp turns, "
      "but lags more. Lower = bouncy, overshoots corners.\n\n"
      "physics.dragConstant -> drag_constant");
  changed |= Slider(
      "min_output_rate (Hz)", p.minOutputRateHz, 60.0f, 480.0f, "%.0f Hz",
      "The fewest modeled points per second. If the pen reports less often, points are added in "
      "between. Higher = rounder fast strokes, more points to store.\n\n"
      "physics.minOutputRateHz -> min_output_rate");
  changed |= Slider(
      "rest_time_limit (ms)", p.restTimeLimitMs, 0.0f, 50.0f, "%.0f ms",
      "When the pen pauses at a corner, the spring pulls the ink onto it, which draws a small "
      "hook. The modeler's clock stops after this much of a pause. Higher = more hook. 0 turns "
      "this fix off.\n\nphysics.restTimeLimitMs");
  changed |= Slider(
      "rest_radius (mm)", p.restRadiusMm, 0.0f, 0.5f, "%.3f mm",
      "Pen movement smaller than this counts as resting, for rest_time_limit. Raise it if a shaky "
      "pen still draws hooks. Too high affects slow writing.\n\nphysics.restRadiusMm");
  changed |= Slider(
      "endOfStrokeStoppingDist", p.endOfStrokeStoppingDistanceMm, 0.001f, 0.1f, "%.4f mm",
      "At pen up the ink still trails behind, and keeps moving until it is this close to where "
      "the pen lifted. Smaller = the end lies more exactly on the pen.\n\n"
      "physics.endOfStrokeStoppingDistanceMm -> end_of_stroke_stopping_distance");
  changed |= Slider(
      "endOfStrokeMaxIterations", p.endOfStrokeMaxIterations, 1, 50,
      "The most steps the ink may take to catch up at pen up. Too low = the stroke ends short of "
      "the pen.\n\nphysics.endOfStrokeMaxIterations -> end_of_stroke_max_iterations");
  return changed;
}

bool ShowWobble(Folio::InkingConfig& s) {
  auto& f = s.filters;
  bool changed = Toggle(
      "Enable Wobble Filter", f.enableWobble,
      "Steadies the small shake of a slowly moving hand by averaging recent samples, before the "
      "spring sees them. Fast strokes are left alone.\n\n"
      "filters.enableWobble -> wobble_smoother_params.is_enabled");
  if (!f.enableWobble) return changed;

  changed |= Slider(
      "Wobble timeout (s)", f.wobbleTimeoutSec, 0.005f, 0.5f, "%.3f s",
      "How much recent time is averaged, for both speed and position. Longer = steadier, but the "
      "ink lags more. Google suggests 2.5 divided by the pen's samples per second.\n\n"
      "filters.wobbleTimeoutSec -> timeout");
  changed |= Slider(
      "Wobble speed_floor", f.wobbleSpeedFloor, 0.0f, 100.0f, "%.2f mm/s",
      "Up to this pen speed the filter works at 100%. Google suggests 2% of the usual writing "
      "speed.\n\nfilters.wobbleSpeedFloor -> speed_floor");
  changed |= Slider(
      "Wobble speed_ceiling", f.wobbleSpeedCeiling, 0.1f, 200.0f, "%.2f mm/s",
      "From this pen speed the filter does nothing; in between it fades out. Google suggests 3% "
      "of the usual writing speed.\n\nfilters.wobbleSpeedCeiling -> speed_ceiling");
  if (f.wobbleSpeedCeiling < f.wobbleSpeedFloor) f.wobbleSpeedCeiling = f.wobbleSpeedFloor + 0.1f;
  return changed;
}

bool ShowLoops(Folio::InkingConfig& s) {
  auto& f = s.filters;
  bool changed = Toggle(
      "Enable Loop Mitigation", f.enableLoopMitigation,
      "A fast loop, as in a cursive e or l, shrinks because the spring takes the inside of the "
      "bend. This moves the ink back toward the pen's real path, more so at higher speed.\n\n"
      "filters.enableLoopMitigation -> loop_contraction_mitigation_params.is_enabled");
  if (f.enableLoopMitigation) {
    changed |= Slider("Loop speed_lower_bound", f.loopSpeedLowerBound, 0.0f, 500.0f, "%.0f mm/s",
                      "Up to this pen speed, the strength at lower speed is used.\n\n"
                      "filters.loopSpeedLowerBound -> speed_lower_bound");
    changed |=
        Slider("Loop speed_upper_bound", f.loopSpeedUpperBound, 10.0f, 1500.0f, "%.0f mm/s",
               "From this pen speed, the strength at upper speed is used. In between it changes "
               "gradually.\n\nfilters.loopSpeedUpperBound -> speed_upper_bound");
    changed |=
        Slider("Strength at lower speed", f.loopStrengthAtLowerSpeed, 0.0f, 1.0f, "%.2f",
               "How much of the spring's result is used when slow. 1 = only the spring, so no "
               "correction. 0 = exactly the pen's path, so no smoothing.\n\n"
               "filters.loopStrengthAtLowerSpeed -> interpolation_strength_at_speed_lower_bound");
    changed |=
        Slider("Strength at upper speed", f.loopStrengthAtUpperSpeed, 0.0f, 1.0f, "%.2f",
               "The same when fast. Lower = fast loops keep their size. It is never more than the "
               "strength at lower speed.\n\n"
               "filters.loopStrengthAtUpperSpeed -> interpolation_strength_at_speed_upper_bound");
    changed |=
        Slider("Loop min speed window", f.loopMinSpeedWindowSec, 0.005f, 0.2f, "%.3f s",
               "The pen speed is averaged over this long. Longer = calmer changes between the two "
               "strengths, but they come later.\n\n"
               "filters.loopMinSpeedWindowSec -> min_speed_sampling_window");
  }

  // Loop mitigation cannot work without it, so the library switches it on as well
  bool isOn = s.physics.useStrokeNormalProjection || f.enableLoopMitigation;
  ImGui::BeginDisabled(f.enableLoopMitigation);
  if (Toggle("stroke_normal_projection", isOn,
             "Each modeled point takes its pressure and tilt from a place on the pen's real path. "
             "Off = the nearest place. On = the place straight sideways from the ink's direction, "
             "which is more exact in bends. By itself it does not move the line. Always on with "
             "Loop Contraction Mitigation, which needs it.\n\n"
             "physics.useStrokeNormalProjection -> use_stroke_normal_projection")) {
    s.physics.useStrokeNormalProjection = isOn;
    changed = true;
  }
  ImGui::EndDisabled();
  return changed;
}

bool ShowAngleUpsampling(Folio::InkingConfig& s) {
  auto& p = s.physics;
  bool changed = Toggle(
      "Angular Curve Upsampling", p.enableAngleUpsampling,
      "Adds points where the line turns sharply between two samples, so that bends are round "
      "instead of made of straight pieces.\n\n"
      "physics.enableAngleUpsampling -> max_estimated_angle_to_traverse_per_input (-1 when off)");
  if (!p.enableAngleUpsampling) return changed;
  changed |= DegreeSlider(
      "Max Angle per Sample", p.maxEstimatedAngleRad, 2.0f, 30.0f, "%.1f deg",
      "The most the line may turn from one point to the next. Smaller = rounder, more points.\n\n"
      "physics.maxEstimatedAngleRad -> max_estimated_angle_to_traverse_per_input");
  return changed;
}

bool ShowKalman(Folio::InkingConfig::Prediction& p) {
  bool changed = false;
  changed |= Slider(
      "Prediction Duration (ms)", p.durationMs, 0.0f, 50.0f, "%.1f ms",
      "How far into the future the ink is drawn ahead of the pen. Longer hides more latency but "
      "guesses wrong more often. 0 = no guess, the ink only catches up with the pen.\n\n"
      "prediction.durationMs -> prediction_interval");
  changed |= Slider(
      "Acceleration Weight", p.accelerationWeight, 0.0f, 1.0f, "%.2f",
      "How much speeding up, braking and curving bend the prediction. 0 = it goes straight on at "
      "the same speed.\n\nprediction.accelerationWeight -> acceleration_weight");
  changed |= Slider(
      "Jerk Weight", p.jerkWeight, 0.0f, 1.0f, "%.2f",
      "How much a change in acceleration counts. Higher follows quick movements sooner, but can "
      "overshoot.\n\nprediction.jerkWeight -> jerk_weight");
  changed |= Slider(
      "Process Noise", p.processNoise, 0.001f, 1.0f, "%.3f",
      "How much the Kalman filter expects the pen to change course. Higher = it follows turns "
      "sooner, and is less steady.\n\nprediction.processNoise -> process_noise");
  changed |= Slider(
      "Measurement Noise", p.measurementNoise, 0.01f, 2.0f, "%.3f",
      "How shaky the Kalman filter expects the samples to be. Higher = a steadier prediction that "
      "turns later.\n\nprediction.measurementNoise -> measurement_noise");
  changed |= Slider(
      "Min Stable Iteration", p.minStableIteration, 1, 20,
      "Samples needed after pen down before predicting, because the first guesses are poor.\n\n"
      "prediction.minStableIteration -> min_stable_iteration");
  changed |= Slider(
      "Min Catchup Velocity", p.minCatchupVelocity, 0.0f, 1.0f, "%.3f mm/s",
      "The prediction first closes the gap between the ink and the pen. This is the slowest it "
      "may do that. Google suggests a thousandth of the usual writing speed.\n\n"
      "prediction.minCatchupVelocity -> min_catchup_velocity");
  return changed;
}

// Folio's own limits on the prediction, after the Kalman filter
bool ShowTail(Folio::InkingConfig::Prediction& p) {
  bool changed = false;
  changed |= Toggle("Shorten Tail on Curves", p.shortenOnTurns,
                    "Makes the predicted tail shorter the more the line bends. It is gone at the "
                    "Turn Threshold.\n\nprediction.shortenOnTurns");
  if (p.shortenOnTurns) {
    changed |= Slider("Bend Check Length (mm)", p.turnStretchMm, 0.2f, 5.0f, "%.1f mm",
                      "The bend is the angle between the last two stretches of line, each this "
                      "long on screen. Longer notices wider curves, but later.\n\n"
                      "prediction.turnStretchMm");
  }
  changed |= Toggle("Suppress on Sharp Turns", p.suppressOnTurns,
                    "No tail at all at a sharp corner, where it would stick out as a spike.\n\n"
                    "prediction.suppressOnTurns");
  if (p.shortenOnTurns || p.suppressOnTurns) {
    changed |= DegreeSlider("Turn Threshold (deg)", p.turnSuppressionThresholdRad, 5.0f, 120.0f,
                            "%.0f deg",
                            "A turn from this angle has no tail. Used by both switches above.\n\n"
                            "prediction.turnSuppressionThresholdRad");
  }
  if (p.suppressOnTurns) {
    changed |= Slider("Max Curvature cos(theta)", p.maxCurvatureCosTheta, 0.5f, 0.99f, "%.3f",
                      "A second check, on the last three modeled points: no tail if the cosine of "
                      "their bend is below this. 0.866 is 30 degrees. Higher = gone at smaller "
                      "bends.\n\nprediction.maxCurvatureCosTheta");
  }
  changed |= Slider("Extra Tail Reach (mm)", p.extraReachMm, 0.0f, 2.0f, "%.2f mm",
                    "The tail may go as far ahead of the pen as speed x Prediction Duration, plus "
                    "this.\n\nprediction.extraReachMm");
  changed |= Slider("Drop Stale Tail After (ms)", p.staleAfterMs, 0.0f, 200.0f, "%.0f ms",
                    "Removes the tail if the pen has sent nothing for this long: it was a guess "
                    "for a moment that has passed. 0 = keep it.\n\nprediction.staleAfterMs");
  changed |= Slider("Min Speed for Prediction", p.minSpeedMmPerSec, 0.0f, 300.0f, "%.0f mm/s",
                    "No tail below this pen speed. A slow pen has little lag to hide, and the "
                    "tail would flicker.\n\nprediction.minSpeedMmPerSec");

  changed |= Toggle("Taper Predicted Tip", p.taperTip,
                    "Narrows the tail toward its tip, so that a wrong guess is less visible.\n\n"
                    "prediction.taperTip");
  if (p.taperTip) {
    changed |= Slider("Tip Taper Ratio", p.tipTaperRatio, 0.0f, 1.0f, "%.2f",
                      "The narrowest the tip gets, as a part of the line's width. 0 = a point, "
                      "1 = full width.\n\nprediction.tipTaperRatio");
    changed |= Slider("Tip Max Slope", p.tipMaxSlope, 0.0f, 2.0f, "%.2f",
                      "The most radius lost per mm of tail, so that a short tail stays blunt. "
                      "0 = no narrowing.\n\nprediction.tipMaxSlope");
  }
  changed |= Toggle("Distance-Attenuated Fade", p.fadeEnable,
                    "Makes the tail more see-through further from the pen, where the guess is "
                    "less certain.\n\nprediction.fadeEnable");
  if (p.fadeEnable) {
    changed |= Slider("Fade Start (mm)", p.fadeStartMm, 0.0f, 5.0f, "%.2f mm",
                      "The fade begins this far along the tail.\n\nprediction.fadeStartMm");
    changed |= Slider("Fade End Alpha", p.fadeEndAlpha, 0.0f, 1.0f, "%.2f",
                      "Opacity at the far end. 0 = invisible, 1 = solid.\n\n"
                      "prediction.fadeEndAlpha");
  }
  return changed;
}

bool ShowPrediction(Folio::InkingConfig& s) {
  auto& p = s.prediction;
  bool changed = Toggle(
      "Enable Kalman Prediction", p.enable,
      "Draws a temporary tail ahead of the pen, to hide the delay of the screen. It is replaced "
      "as real samples arrive, and never kept in the finished stroke.\n\n"
      "prediction.enable -> prediction_params");
  if (!p.enable) return changed;
  if (ImGui::Button("Reset Prediction to Defaults")) {
    p = {};
    changed = true;
  }
  changed |= ShowKalman(p);
  ImGui::SeparatorText("Flicker & Overshoot");
  changed |= ShowTail(p);
  return changed;
}

class ModelerTab : public Tab {
 private:
  Inspected& m_inspected;
  bool m_showPolyline = true;
  bool m_showCrosshairs = false;
  bool m_showDots = false;
  bool m_showCenterline = true;
  bool m_showPrediction = true;

 public:
  explicit ModelerTab(Inspected& inspected) : m_inspected(inspected) {}

  [[nodiscard]] const char* GetName() const override { return "Modeler"; }
  [[nodiscard]] Step GetLastStep() const override { return Step::Path; }

  void ShowSettings() override {
    TunePen(
        m_inspected.pen,
        [this](Folio::InkingConfig& s) {
          const auto isOpen = [](const char* title) {
            return ImGui::CollapsingHeader(title, ImGuiTreeNodeFlags_DefaultOpen);
          };
          bool changed = false;
          if (isOpen("Latency Simulation")) {
            ShowSimulatedLatency(m_inspected.pen.EditSimulatedLatencyMs());
          }
          if (isOpen("Pen Contact")) ShowPenContact(m_inspected.input);
          if (isOpen("Spring-Mass-Damper ODE")) changed |= ShowSpring(s);
          if (isOpen("Wobble / Tremor Filter")) changed |= ShowWobble(s);
          if (isOpen("Loop Contraction Mitigation")) changed |= ShowLoops(s);
          if (isOpen("Kalman Prediction")) changed |= ShowPrediction(s);
          if (isOpen("Angular Upsampling")) changed |= ShowAngleUpsampling(s);
          return changed;
        },
        [](Folio::InkingConfig& s, const Folio::InkingConfig& defaults) {
          s.physics = defaults.physics;
          s.filters = defaults.filters;
          s.prediction = defaults.prediction;
        });
  }

  void ShowMarkButtons() override {
    MarkButton("Raw polyline", kSampleColor, m_showPolyline);
    MarkButton("Raw crosshairs", kSampleColor, m_showCrosshairs);
    MarkButton("Raw dots", kSampleColor, m_showDots);
    MarkButton("Modeled centerline", kSmoothedColor, m_showCenterline);
    MarkButton("Kalman prediction", kGuessColor, m_showPrediction);
  }

  void ShowData() override {
    const Recording& r = m_inspected.recording;
    {
      const double momentSec = m_inspected.GetMomentSec();
      ValueTable table(11.0f, 11.0f);
      table.Row("Time", "%.0f ms", (momentSec - m_inspected.GetStartSec()) * 1000.0);
      table.Row("Raw samples", "%zu", r.samples.size());
      table.Row("Modeled", "%zu", r.smoothed.size());
      if (!r.smoothed.empty()) {
        const Folio::StrokePoint& point = FindAt(r.smoothed, momentSec);
        table.Row("Speed", "%.0f mm/s", point.speed);
        table.Row("Spring lag", "%.2f mm", Distance(FindAt(r.samples, momentSec), point));
      }
      table.Row("Per sample", "%.4f ms", r.allSamplesMs / static_cast<double>(r.samples.size()));
    }
    ShowGraphs(m_inspected, {MakeSpeedGraph(m_inspected), MakeBehindGraph(m_inspected),
                             MakeSampleGapGraph(m_inspected)});
  }

  void DrawMarks(Screen& screen) override {
    const Recording& r = m_inspected.recording;
    if (m_showPolyline) {
      for (size_t i = 1; i < r.samples.size(); ++i) {
        screen.DrawLine(r.samples[i - 1], r.samples[i], kSampleColor);
      }
    }
    if (m_showCrosshairs) {
      for (const auto& sample : r.samples) screen.DrawCross(sample, 3.5f, kSampleColor);
    }
    if (m_showDots) DrawDots(screen, r.samples, 2.5f, kSampleColor);
    if (m_showCenterline) DrawLines(screen, r.smoothed, kSmoothedColor);
    if (m_showPrediction) {
      DrawLines(screen, r.guess, kGuessColor);
      DrawDots(screen, r.guess, 2.5f, kGuessColor);
    }
  }
};

}  // namespace

std::unique_ptr<Tab> MakeModelerTab(Inspected& inspected) {
  return std::make_unique<ModelerTab>(inspected);
}

}  // namespace Inspector
