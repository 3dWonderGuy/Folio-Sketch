/**
 * =========================================================================================
 * @file inspectorV2.0/ui/tabs/tab_dynamics.cpp
 * @brief Workspace 2: Width Evaluator, Velocity Dynamics & Pressure Calibration
 * =========================================================================================
 */

#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/layer_manager.hpp"
#include "engine/stylus_dynamics.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Folio::V2 {
namespace {

/// A named speed-thinning setup, tuned by hand with a stylus. Fields match InkingConfig::Dynamics.
struct SpeedThinningPreset {
    const char* name;
    float startSpeed;           // mm/s
    float fullSpeed;            // mm/s
    float minWidthRatio;
    float speedSmoothingMs;
    float thinningDistanceMm;
    float recoveryDistanceMm;
};

constexpr SpeedThinningPreset kSpeedThinningPresets[] = {
    { "Preset 1 (full at 250 mm/s, thins over 10 mm)", 140.0f, 250.0f, 0.3f, 0.0f, 10.0f, 20.0f },
    { "Preset 2 (full at 300 mm/s, thins over 5 mm)",  140.0f, 300.0f, 0.3f, 0.0f,  5.0f, 20.0f },
};

/// Raw pen pressure (x) against calibrated pressure (y), with the last stroke's samples marked on the curve
void RenderPressureCurve(const LayerManager& layerManager, const InkingConfig& config, float baseWidth) {
    const float side = std::min(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize() * 14.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + side, p0.y + side);
    const auto toScreen = [&](float x, float y) { return ImVec2(p0.x + x * side, p1.y - y * side); };

    ImGui::InvisibleButton("pressureCurve", ImVec2(side, side));
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p0, p1, IM_COL32(20, 24, 32, 255));
    for (int i = 1; i < 4; ++i) {
        const float f = 0.25f * static_cast<float>(i);
        draw->AddLine(toScreen(f, 0.0f), toScreen(f, 1.0f), IM_COL32(255, 255, 255, 25));
        draw->AddLine(toScreen(0.0f, f), toScreen(1.0f, f), IM_COL32(255, 255, 255, 25));
    }
    draw->AddLine(toScreen(0.0f, 0.0f), toScreen(1.0f, 1.0f), IM_COL32(255, 255, 255, 60)); // linear reference

    constexpr int kSteps = 128;
    ImVec2 curve[kSteps + 1];
    for (int i = 0; i <= kSteps; ++i) {
        const float x = static_cast<float>(i) / kSteps;
        curve[i] = toScreen(x, StylusDynamics::CalibratePressure(x, config));
    }
    draw->AddPolyline(curve, kSteps + 1, IM_COL32(255, 215, 40, 255), 0, 2.5f);

    for (const auto& s : layerManager.GetGraphRawSamples()) {
        const float x = std::clamp(s.pressure, 0.0f, 1.0f);
        draw->AddCircleFilled(toScreen(x, StylusDynamics::CalibratePressure(x, config)), 3.0f, IM_COL32(255, 90, 90, 200));
    }
    draw->AddRect(p0, p1, IM_COL32(120, 160, 200, 140));

    // Same mapping as the engine: calibrated pressure picks a width between the min and max ratios
    const float minFrac = std::min(config.dynamics.minWidthMultiplier, config.dynamics.maxWidthMultiplier);
    const float maxFrac = std::max(config.dynamics.minWidthMultiplier, config.dynamics.maxWidthMultiplier);
    const auto widthMm = [&](float raw) {
        return baseWidth * (minFrac + StylusDynamics::CalibratePressure(raw, config) * (maxFrac - minFrac));
    };
    if (ImGui::IsItemHovered()) {
        const float x = std::clamp((ImGui::GetMousePos().x - p0.x) / side, 0.0f, 1.0f);
        ImGui::SetTooltip("raw %.2f -> %.2f (%.2f mm)", x, StylusDynamics::CalibratePressure(x, config), widthMm(x));
    }
    ImGui::TextDisabled("Across: raw pen pressure. Up: after the curve.");
    ImGui::TextDisabled("Red dots: pressures used in your last stroke.");
    ImGui::Text("Width: %.2f mm light, %.2f mm half, %.2f mm full", widthMm(0.0f), widthMm(0.5f), widthMm(1.0f));
}

} // namespace

void RenderTabDynamics(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw) {
    if (gui.currentWorkspaceTab == 1) {
        auto& liveEngine = layerManager.GetLiveEngine();
        auto config = liveEngine.GetConfig();
        auto& style = layerManager.GetPen();
        bool configDirty = false;
        bool styleDirty = false;

        ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "Dynamic Radius (r_i) Evaluation & Width Curve");

        ImGui::SeparatorText("Dynamic Inputs");
        if (ImGui::Checkbox("Pressure Thinning", &config.dynamics.usePressure)) {
            style.usePressure = config.dynamics.usePressure;
            configDirty = true;
        }
        HelpTooltip("Varies stroke thickness based on how hard you press the stylus against the screen.");
        ImGui::SameLine();
        if (ImGui::Checkbox("Velocity Thinning", &config.dynamics.useVelocity)) {
            style.useVelocity = config.dynamics.useVelocity;
            configDirty = true;
        }
        HelpTooltip("Thins the stroke as the pen moves faster, simulating reduced ink flow during quick flicks (never thicker than 100%).");
        ImGui::SameLine();
        if (ImGui::Checkbox("Tilt", &config.dynamics.useTilt)) {
            style.useTilt = config.dynamics.useTilt;
            configDirty = true;
        }
        HelpTooltip("Widens the stroke when you tilt the stylus sideways, like shading with the edge of a pencil.");

        if (config.dynamics.useTilt) {
            configDirty |= ImGui::SliderFloat("Tilt Smoothing", &config.dynamics.tiltSmoothingDistanceMm, 0.0f, 20.0f, "%.1f mm");
            HelpTooltip("Pen travel over which a tilt change takes effect. Longer hides jitter. 0 = off.");
            configDirty |= ImGui::SliderFloat("maxTiltWidthMultiplier", &config.dynamics.maxTiltWidthMultiplier, 1.0f, 5.0f, "%.2f");
            HelpTooltip("Maximum width multiplier reached when the stylus is tilted flat to tiltMaxAngle.");
            float tiltDeadDeg = config.dynamics.tiltDeadzoneRad * 57.2957795f;
            if (ImGui::SliderFloat("tiltDeadzone (deg)", &tiltDeadDeg, 0.0f, 45.0f, "%.1f°")) {
                config.dynamics.tiltDeadzoneRad = tiltDeadDeg / 57.2957795f;
                configDirty = true;
            }
            HelpTooltip("Tilt angle from vertical below which tilt widening is ignored, so normal upright writing stays crisp.");
            float tiltMaxDeg = config.dynamics.tiltMaxAngleRad * 57.2957795f;
            if (ImGui::SliderFloat("tiltMaxAngle (deg)", &tiltMaxDeg, 30.0f, 85.0f, "%.1f°")) {
                config.dynamics.tiltMaxAngleRad = tiltMaxDeg / 57.2957795f;
                configDirty = true;
            }
            HelpTooltip("Tilt angle at which stroke width reaches full maxTiltWidthMultiplier.");
        }

        ImGui::SeparatorText("Pressure Width Bounds");
        styleDirty  |= ImGui::SliderFloat("baseWidth (mm)", &style.widthMm, 0.1f, 13.0f, "%.2f mm");
        HelpTooltip("Nominal pen diameter before pressure, velocity, or tilt scaling is applied.");
        configDirty |= ImGui::SliderFloat("minWidthRatio", &config.dynamics.minWidthMultiplier, 0.05f, 1.0f, "%.2f");
        HelpTooltip("Minimum fraction of baseWidth at zero stylus pressure.");
        configDirty |= ImGui::SliderFloat("maxWidthRatio", &config.dynamics.maxWidthMultiplier, 0.5f, 4.0f, "%.2f");
        HelpTooltip("Maximum fraction of baseWidth at full (100%) stylus pressure.");

        ImGui::SeparatorText("Velocity Thinning (on-screen mm)");
        auto& dyn = config.dynamics;
        const char* current = "Custom";
        for (const auto& p : kSpeedThinningPresets) {
            if (dyn.velocityDeadzoneSpeed == p.startSpeed && dyn.velocityThinningMaxSpeed == p.fullSpeed &&
                dyn.velocityMinWidthRatio == p.minWidthRatio && dyn.speedSmoothingMs == p.speedSmoothingMs &&
                dyn.thinningDistanceMm == p.thinningDistanceMm && dyn.recoveryDistanceMm == p.recoveryDistanceMm) {
                current = p.name;
            }
        }
        if (ImGui::BeginCombo("Preset", current)) {
            for (const auto& p : kSpeedThinningPresets) {
                if (ImGui::Selectable(p.name, current == p.name)) {
                    dyn.velocityDeadzoneSpeed = p.startSpeed;
                    dyn.velocityThinningMaxSpeed = p.fullSpeed;
                    dyn.velocityMinWidthRatio = p.minWidthRatio;
                    dyn.speedSmoothingMs = p.speedSmoothingMs;
                    dyn.thinningDistanceMm = p.thinningDistanceMm;
                    dyn.recoveryDistanceMm = p.recoveryDistanceMm;
                    dyn.useVelocity = style.useVelocity = true;
                    configDirty = true;
                }
            }
            ImGui::EndCombo();
        }
        configDirty |= ImGui::SliderFloat("Start Speed", &config.dynamics.velocityDeadzoneSpeed, 0.0f, 300.0f, "%.0f mm/s");
        HelpTooltip("Writing at or below this speed keeps full width.");
        configDirty |= ImGui::SliderFloat("Full Thinning Speed", &config.dynamics.velocityThinningMaxSpeed, 50.0f, 800.0f, "%.0f mm/s");
        HelpTooltip("Speed at which the line reaches its thinnest.");
        configDirty |= ImGui::SliderFloat("Min Width Ratio", &config.dynamics.velocityMinWidthRatio, 0.05f, 1.0f, "%.2f");
        HelpTooltip("Width of the fastest strokes, as a fraction of normal.");
        configDirty |= ImGui::SliderFloat("Speed Filter", &config.dynamics.speedSmoothingMs, 0.0f, 100.0f, "%.0f ms");
        HelpTooltip("Averages pen speed over this time. Raise it if the width flickers thick/thin; too high and width reacts late.");
        configDirty |= ImGui::SliderFloat("Thinning Distance", &config.dynamics.thinningDistanceMm, 0.2f, 20.0f, "%.1f mm");
        HelpTooltip("Pen travel over which the line thins. Shorter reacts faster.");
        configDirty |= ImGui::SliderFloat("Recovery Distance", &config.dynamics.recoveryDistanceMm, 2.0f, 100.0f, "%.0f mm");
        HelpTooltip("Pen travel over which it fattens again. Longer hides corner bulges.");

        RenderStrokeGraphs(layerManager, needsRedraw);

        ImGui::SeparatorText("Digitizer Pressure Curve");
        configDirty |= ImGui::Checkbox("enablePressureCurve", &config.calibration.enablePressureCurve);
        HelpTooltip("Remaps raw hardware stylus pressure through a deadzone, saturation ceiling, and gamma response curve.");
        if (config.calibration.enablePressureCurve) {
            configDirty |= ImGui::SliderFloat("Pressure Gamma", &config.calibration.pressureGamma, 0.25f, 3.0f, "%.2f");
            HelpTooltip("Bends the pressure response: < 1.0 makes light touches thicker; > 1.0 requires firmer pressure to widen.");
            configDirty |= ImGui::SliderFloat("Pressure Deadzone Min", &config.calibration.pressureDeadzoneMin, 0.0f, 0.25f, "%.3f");
            HelpTooltip("Raw pressure values below this are clamped to 0, suppressing accidental heavy starts or digitizer noise.");
            configDirty |= ImGui::SliderFloat("Pressure Saturation Max", &config.calibration.pressureSaturationMax, 0.50f, 1.0f, "%.3f");
            HelpTooltip("Raw pressure values above this map to 100%, so you don't have to press dangerously hard to reach full width.");
        }

        RenderPressureCurve(layerManager, config, style.widthMm);

        ImGui::SeparatorText("Gaussian Peak Smoothing & Tail Taper");
        configDirty |= ImGui::Checkbox("enableGaussianRadiusSmoothing", &config.dynamics.enableGaussianRadiusSmoothing);
        HelpTooltip("After pen-up, smoothly averages stroke radii along arc length to turn sharp width spikes into gentle hills.");
        if (config.dynamics.enableGaussianRadiusSmoothing) {
            configDirty |= ImGui::SliderFloat("Gaussian Sigma", &config.dynamics.radiusSmoothingKernelSigmaMm, 0.5f, 15.0f, "%.1f");
            HelpTooltip("Spatial spread of the Gaussian smoothing kernel along the stroke. Larger = broader, softer width transitions.");
            configDirty |= ImGui::SliderInt("Smoothing Passes", &config.dynamics.radiusSmoothingPasses, 1, 5);
            HelpTooltip("How many times the Gaussian radius smoothing pass is repeated on the finished stroke.");
        }
        configDirty |= ImGui::SliderFloat("tailTaperLength (mm)", &config.dynamics.tailTaperLengthMm, 0.0f, 20.0f, "%.1f mm");
        HelpTooltip("Distance at the end of a finished stroke over which the width tapers down to a fine tip (0 = disabled).");
        if (config.dynamics.tailTaperLengthMm > 0.0f) {
            configDirty |= ImGui::SliderFloat("tailTaperPower", &config.dynamics.tailTaperPower, 0.5f, 3.0f, "%.2f");
            HelpTooltip("Shape of the tail taper: 1.0 = linear wedge, > 1.0 = faster drop-off near the very end.");
        }

        ImGui::SeparatorText("Radius Overlays & Width Curve Plot");
        ImGui::Checkbox("Show Hollow Radius Discs (r_i)", &gui.showRadiusDiscs);
        HelpTooltip("Draws hollow circles at each modeled point showing the exact evaluated radius (r_i).");

        // Compute arc-length parameterized radius profile for PlotLines
        const auto& ptsForPlot = layerManager.IsLiveInkingActive() ? liveEngine.GetLiveModeledPoints() : layerManager.GetLastFinishedPoints();

        gui.arcLengthPlotSamples.clear();
        float totalArcLen = 0.0f;
        float minR = 0.0f, maxR = 1.0f;

        if (!ptsForPlot.empty()) {
            minR = ptsForPlot[0].r;
            maxR = ptsForPlot[0].r;
            for (size_t i = 1; i < ptsForPlot.size(); ++i) {
                float ds = static_cast<float>(std::hypot(ptsForPlot[i].x - ptsForPlot[i - 1].x,
                                                         ptsForPlot[i].y - ptsForPlot[i - 1].y));
                totalArcLen += ds;
                minR = std::min(minR, ptsForPlot[i].r);
                maxR = std::max(maxR, ptsForPlot[i].r);
            }

            constexpr int kSampleCount = 120;
            gui.arcLengthPlotSamples.resize(kSampleCount);
            for (int b = 0; b < kSampleCount; ++b) {
                float targetS = (static_cast<float>(b) / static_cast<float>(kSampleCount - 1)) * totalArcLen;
                float accum = 0.0f;
                float foundR = ptsForPlot.back().r;
                for (size_t i = 1; i < ptsForPlot.size(); ++i) {
                    float ds = static_cast<float>(std::hypot(ptsForPlot[i].x - ptsForPlot[i - 1].x,
                                                             ptsForPlot[i].y - ptsForPlot[i - 1].y));
                    if (accum + ds >= targetS || i + 1 == ptsForPlot.size()) {
                        float t = (ds > 1e-4f) ? std::clamp((targetS - accum) / ds, 0.0f, 1.0f) : 0.0f;
                        foundR = ptsForPlot[i - 1].r + t * (ptsForPlot[i].r - ptsForPlot[i - 1].r);
                        break;
                    }
                    accum += ds;
                }
                gui.arcLengthPlotSamples[b] = foundR;
            }
        }

        if (!gui.arcLengthPlotSamples.empty()) {
            char overlayBuf[96];
            std::snprintf(overlayBuf, sizeof(overlayBuf),
                          "r in [%.2f, %.2f] | ArcLen: %.1f px", minR, maxR, totalArcLen);
            float plotMax = std::max(maxR * 1.15f, 1.0f);
            ImGui::PlotLines("Radius vs Arc-Length",
                             gui.arcLengthPlotSamples.data(),
                             static_cast<int>(gui.arcLengthPlotSamples.size()),
                             0,
                             overlayBuf,
                             0.0f,
                             plotMax,
                             ImVec2(0.0f, 90.0f));
        } else {
            const float zeroVal = 0.0f;
            ImGui::PlotLines("Radius vs Arc-Length", &zeroVal, 1, 0, "No stroke data", 0.0f, 1.0f, ImVec2(0.0f, 90.0f));
        }

        if (configDirty || styleDirty) {
            liveEngine.SetConfig(config);
            if (!layerManager.IsLiveInkingActive()) {
                layerManager.ReplayRawStroke();
            }
            needsRedraw = true;
        }

    }
}

} // namespace Folio::V2
