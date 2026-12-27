/**
 * =========================================================================================
 * @file inspectorV2.0/ui/tabs/tab_modeler.cpp
 * @brief Workspace 1: Centerline ODE Physics, Wobble Filter & Prediction Controls
 * =========================================================================================
 */

#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/layer_manager.hpp"
#include <imgui.h>
#include <cstdio>
#include <string>

namespace Folio::V2 {

void RenderTabModeler(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw) {
    if (gui.currentWorkspaceTab == 0) {
        auto& inkEngine = layerManager.GetLiveEngine();
        auto config = inkEngine.GetConfig();
        bool configDirty = false;

        ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "Google Ink Stroke Modeler ODE & Centerline Physics");

        if (ImGui::CollapsingHeader("Global Hardware Latency Simulation", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::SliderFloat("Simulated Latency", &gui.simulatedLatencyMs, 0.0f, 250.0f, "%.0f ms");
            HelpTooltip("Adds an artificial delay before pen events reach the ink engine, letting you feel how prediction and smoothing compensate for slow screens or styluses.");
            if (gui.simulatedLatencyMs > 0.0f) {
                ImGui::SameLine();
                if (ImGui::Button("Reset##lat")) {
                    gui.simulatedLatencyMs = 0.0f;
                }
                ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.2f, 1.0f),
                                   "Simulating +%.0f ms artificial pen-to-ink pipeline delay.", gui.simulatedLatencyMs);
            } else {
                ImGui::TextDisabled("0 ms: Native real-time digitizer throughput.");
            }
        }

        if (ImGui::CollapsingHeader("Spring-Mass-Damper ODE & Rate", ImGuiTreeNodeFlags_DefaultOpen)) {
            configDirty |= ImGui::SliderFloat("spring_constant (k/m)", &config.physics.springMassConstant,
                                              0.00005f, 0.00500f, "%.5f");
            HelpTooltip("Stiffness of the virtual spring pulling the ink tip toward your pen. Higher = snappier and closer to raw input; lower = heavier, smoother lag.");
            configDirty |= ImGui::SliderFloat("drag_coefficient (gamma)", &config.physics.dragConstant,
                                              10.0f, 300.0f, "%.1f");
            HelpTooltip("Air/paper friction damping the spring. Higher = less overshoot and wobble around sharp turns; lower = bouncier curves.");
            configDirty |= ImGui::SliderFloat("min_output_rate (Hz)", &config.physics.minOutputRateHz,
                                              60.0f, 480.0f, "%.0f Hz");
            HelpTooltip("Minimum number of modeled ink samples generated per second. Higher = smoother curves on fast strokes, slightly more CPU work.");
            configDirty |= ImGui::SliderFloat("rest_time_limit (ms)", &config.physics.restTimeLimitMs,
                                              0.0f, 50.0f, "%.0f ms");
            HelpTooltip("How much of a pen pause the model sees. Higher lets the tip spring back to the resting pen, which draws a hook. 0 turns this fix off.");
            configDirty |= ImGui::SliderFloat("rest_radius (mm)", &config.physics.restRadiusMm,
                                              0.0f, 0.5f, "%.3f mm");
            HelpTooltip("Pen movement smaller than this counts as resting. Raise it if a jittery pen still hooks; too high affects slow writing.");
            configDirty |= ImGui::SliderFloat("endOfStrokeStoppingDist (mm)", &config.physics.endOfStrokeStoppingDistanceMm,
                                              0.001f, 0.100f, "%.4f mm");
            HelpTooltip("How close the trailing spring tip must get to your lift point before stopping when you pick up the pen. Smaller = tighter tail snap.");
            configDirty |= ImGui::SliderInt("endOfStrokeMaxIterations", &config.physics.endOfStrokeMaxIterations,
                                            1, 50);
            HelpTooltip("Maximum extra physics steps allowed to let the ink catch up to your pen-up point.");
        }

        if (ImGui::CollapsingHeader("Wobble / Tremor Filter", ImGuiTreeNodeFlags_DefaultOpen)) {
            configDirty |= ImGui::Checkbox("Enable Wobble Filter", &config.filters.enableWobble);
            HelpTooltip("Smooths out tiny hand jitter when moving slowly, while leaving fast strokes crisp and responsive.");
            if (config.filters.enableWobble) {
                configDirty |= ImGui::SliderFloat("Wobble timeout (s)", &config.filters.wobbleTimeoutSec,
                                                  0.005f, 0.500f, "%.3f s");
                HelpTooltip("Time window used to average recent pen positions when estimating hand tremor.");
                configDirty |= ImGui::SliderFloat("Wobble speed_floor", &config.filters.wobbleSpeedFloor,
                                                  0.0f, 100.0f, "%.2f mm/s");
                HelpTooltip("Below this pen speed, wobble smoothing is at 100% strength to steady slow, careful lines.");
                configDirty |= ImGui::SliderFloat("Wobble speed_ceiling", &config.filters.wobbleSpeedCeiling,
                                                  0.1f, 200.0f, "%.2f mm/s");
                HelpTooltip("Above this pen speed, wobble smoothing fades to 0% so fast handwriting stays sharp.");
                if (config.filters.wobbleSpeedCeiling < config.filters.wobbleSpeedFloor) {
                    config.filters.wobbleSpeedCeiling = config.filters.wobbleSpeedFloor + 0.1f;
                }
                ImGui::TextDisabled("Smoothing = 100%% at <= floor, tapering smoothly to 0%% at >= ceiling.");
            }
        }

        if (ImGui::CollapsingHeader("Loop Contraction Mitigation & Normal Projection", ImGuiTreeNodeFlags_DefaultOpen)) {
            if (ImGui::Checkbox("Loop Contraction Mitigation", &config.filters.enableLoopMitigation)) {
                if (config.filters.enableLoopMitigation) {
                    config.physics.useStrokeNormalProjection = true;
                }
                configDirty = true;
            }
            HelpTooltip("Prevents fast cursive loops (like 'e' and 'l') from shrinking inward due to spring lag.");
            if (config.filters.enableLoopMitigation) {
                configDirty |= ImGui::SliderFloat("Loop speed_lower (mm/s)", &config.filters.loopSpeedLowerBound,
                                                  0.0f, 500.0f, "%.0f mm/s");
                HelpTooltip("Speed where loop mitigation starts kicking in.");
                configDirty |= ImGui::SliderFloat("Loop speed_upper (mm/s)", &config.filters.loopSpeedUpperBound,
                                                  10.0f, 1500.0f, "%.0f mm/s");
                HelpTooltip("Speed where loop mitigation reaches its full upper-speed strength.");
                configDirty |= ImGui::SliderFloat("Strength at lower speed", &config.filters.loopStrengthAtLowerSpeed,
                                                  0.0f, 1.0f, "%.2f (1.0=standard spring)");
                HelpTooltip("1.0 = normal spring smoothing at slow speeds; 0.0 = snaps strictly to raw pen path.");
                configDirty |= ImGui::SliderFloat("Strength at upper speed", &config.filters.loopStrengthAtUpperSpeed,
                                                  0.0f, 1.0f, "%.2f (0=raw, 1=spring)");
                HelpTooltip("Lower values pull fast loops outward closer to your actual pen path to keep them round.");
                configDirty |= ImGui::SliderFloat("Loop min speed window", &config.filters.loopMinSpeedWindowSec,
                                                  0.005f, 0.200f, "%.3f s");
                HelpTooltip("Time window used to measure the minimum pen speed during a turn.");
                ImGui::TextDisabled("Lower strength pulls high-speed cursive loops closer to raw points.");
            }
            if (ImGui::Checkbox("use_stroke_normal_projection", &config.physics.useStrokeNormalProjection)) {
                if (!config.physics.useStrokeNormalProjection && config.filters.enableLoopMitigation) {
                    config.filters.enableLoopMitigation = false;
                }
                configDirty = true;
            }
            HelpTooltip("Projects the modeled ink outward along the curve normal so tight bends stay faithful to your pen.");
        }

        if (ImGui::CollapsingHeader("Kalman Prediction Engine (Ahead of Pen)", ImGuiTreeNodeFlags_DefaultOpen)) {
            configDirty |= ImGui::Checkbox("Enable Kalman Prediction", &config.prediction.enable);
            HelpTooltip("Draws a temporary predicted tip slightly ahead of your pen to hide screen/input latency.");
            if (config.prediction.enable) {
                if (ImGui::Button("Reset Prediction to Defaults")) {
                    config.prediction = InkingConfig::Prediction{};
                    configDirty = true;
                }
                configDirty |= ImGui::SliderFloat("Prediction Duration (ms)", &config.prediction.durationMs,
                                                  0.0f, 50.0f, "%.1f ms");
                HelpTooltip("How far into the future (in milliseconds) to project the ink ahead of the pen tip.");
                configDirty |= ImGui::SliderFloat("Acceleration Weight", &config.prediction.accelerationWeight,
                                                  0.0f, 1.0f, "%.2f (0 = const velocity)");
                HelpTooltip("How much curving/speeding-up affects the prediction. 0 = straight line extrapolation.");
                configDirty |= ImGui::SliderFloat("Jerk Weight", &config.prediction.jerkWeight,
                                                  0.0f, 1.0f, "%.2f");
                HelpTooltip("How much sudden changes in acceleration influence prediction. Higher reacts faster but can overshoot.");
                configDirty |= ImGui::SliderFloat("Process Noise", &config.prediction.processNoise,
                                                  0.001f, 1.0f, "%.3f");
                HelpTooltip("Kalman filter trust in sudden motion changes. Higher = follows fast turns sooner, noisier.");
                configDirty |= ImGui::SliderFloat("Measurement Noise", &config.prediction.measurementNoise,
                                                  0.01f, 2.0f, "%.3f");
                HelpTooltip("Expected jitter from the pen sensor. Higher = smoother prediction, slightly slower to turn.");
                configDirty |= ImGui::SliderInt("Min Stable Iteration", &config.prediction.minStableIteration, 1, 20);
                HelpTooltip("Number of samples to wait after pen-down before turning on prediction, preventing start glitches.");
                configDirty |= ImGui::SliderFloat("Min Catchup Velocity", &config.prediction.minCatchupVelocity, 0.0f, 1.0f, "%.3f");
                HelpTooltip("Minimum velocity required for prediction to bridge the gap behind the pen.");

                ImGui::TextDisabled("Flicker & Overshoot Suppression");
                configDirty |= ImGui::Checkbox("Shorten Tail on Curves", &config.prediction.shortenOnTurns);
                HelpTooltip("Makes the tail gradually shorter the more the line bends.");
                if (config.prediction.shortenOnTurns) {
                    configDirty |= ImGui::SliderFloat("Bend Check Length (mm)", &config.prediction.turnStretchMm,
                                                      0.2f, 5.0f, "%.1f mm");
                    HelpTooltip("The last two stretches of line, each this long on screen, are compared. Longer reacts to wider curves, and later.");
                }
                configDirty |= ImGui::SliderFloat("Extra Tail Reach (mm)", &config.prediction.extraReachMm,
                                                  0.0f, 2.0f, "%.2f mm");
                HelpTooltip("How far ahead of the pen the tail may go on top of speed x prediction duration.");
                configDirty |= ImGui::SliderFloat("Drop Stale Tail After (ms)", &config.prediction.staleAfterMs,
                                                  0.0f, 200.0f, "%.0f ms (0 = keep)");
                HelpTooltip("Removes the predicted tail when the pen has sent nothing for this long.");
                configDirty |= ImGui::Checkbox("Suppress on Sharp Turns", &config.prediction.suppressOnTurns);
                HelpTooltip("Shortens or disables the predicted tip when you suddenly change direction, avoiding false spikes.");
                if (config.prediction.suppressOnTurns) {
                    float turnDeg = config.prediction.turnSuppressionThresholdRad * 57.2957795f;
                    if (ImGui::SliderFloat("Turn Threshold (deg)", &turnDeg, 5.0f, 120.0f, "%.0f°")) {
                        config.prediction.turnSuppressionThresholdRad = turnDeg / 57.2957795f;
                        configDirty = true;
                    }
                    HelpTooltip("Turn angle sharper than this suppresses the predicted tail.");
                    configDirty |= ImGui::SliderFloat("Max Curvature cos(theta)", &config.prediction.maxCurvatureCosTheta, 0.5f, 0.99f, "%.3f");
                    HelpTooltip("Curvature cosine cutoff for detecting sharp bends in the Kalman path.");
                }
                configDirty |= ImGui::SliderFloat("Min Speed for Prediction (mm/s)", &config.prediction.minSpeedMmPerSec, 0.0f, 300.0f, "%.0f mm/s");
                HelpTooltip("Disables prediction when moving slower than this, since slow strokes don't need lag hiding.");

                configDirty |= ImGui::Checkbox("Taper Predicted Tip", &config.prediction.taperTip);
                HelpTooltip("Narrows the temporary predicted tip so overshoot is less visually distracting.");
                if (config.prediction.taperTip) {
                    configDirty |= ImGui::SliderFloat("Tip Taper Ratio", &config.prediction.tipTaperRatio, 0.0f, 1.0f, "%.2f");
                    HelpTooltip("Width multiplier at the very end of the predicted tip (0 = sharp point, 1 = full width).");
                    configDirty |= ImGui::SliderFloat("Tip Max Slope", &config.prediction.tipMaxSlope,
                                                      0.0f, 2.0f, "%.2f");
                    HelpTooltip("Most radius lost per mm of tail, so a short tail stays blunt. 0 = no narrowing.");
                }

                configDirty |= ImGui::Checkbox("Distance-Attenuated Fade", &config.prediction.fadeEnable);
                HelpTooltip("Gradually makes the predicted tip transparent as it stretches farther from your real pen.");
                if (config.prediction.fadeEnable) {
                    configDirty |= ImGui::SliderFloat("Fade Start (mm)", &config.prediction.fadeStartMm, 0.0f, 5.0f, "%.2f mm");
                    HelpTooltip("Distance ahead of the pen where the fade begins.");
                    configDirty |= ImGui::SliderFloat("Fade End Alpha", &config.prediction.fadeEndAlpha, 0.0f, 1.0f, "%.2f");
                    HelpTooltip("Opacity at the far end of the predicted tip (0 = invisible, 1 = solid).");
                }
            }
        }

        if (ImGui::CollapsingHeader("Physics Angular Upsampling / Curvature Rate", ImGuiTreeNodeFlags_DefaultOpen)) {
            configDirty |= ImGui::Checkbox("Enable Angular Curve Upsampling", &config.physics.enableAngleUpsampling);
            HelpTooltip("Inserts extra points around tight curves so corners stay round instead of turning into flat segments.");
            if (config.physics.enableAngleUpsampling) {
                float angleDeg = config.physics.maxEstimatedAngleRad * 57.2957795f;
                if (ImGui::SliderFloat("Max Angle per Sample", &angleDeg, 2.0f, 30.0f, "%.1f°")) {
                    config.physics.maxEstimatedAngleRad = angleDeg / 57.2957795f;
                    configDirty = true;
                }
                HelpTooltip("Maximum bend angle allowed between two points before inserting an extra sample. Smaller = smoother curves.");
            }
        }

        ImGui::SeparatorText("Live Diagnostics Overlays");
        ImGui::Checkbox("Raw Connected Polyline (Gray 1px Lines)", &gui.showRawPolyline);
        ImGui::Checkbox("Raw Hardware Crosshairs (+)", &gui.showRawCrosshairs);
        ImGui::Checkbox("Raw Input Dots (Red Circles)", &gui.showRawPoints);
        ImGui::Checkbox("Modeled Centerline (Yellow Spline)", &gui.showModeledCenterline);
        ImGui::Checkbox("Kalman Prediction Spine (Cyan Trail)", &gui.showKalmanPrediction);

        if (configDirty) {
            inkEngine.SetConfig(config);
            if (!layerManager.IsLiveInkingActive()) {
                layerManager.ReplayRawStroke();
            }
            needsRedraw = true;
        }

    }
}

} // namespace Folio::V2
