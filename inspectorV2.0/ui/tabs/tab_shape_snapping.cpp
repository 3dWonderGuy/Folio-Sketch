/**
 * =========================================================================================
 * @file inspectorV2.0/ui/tabs/tab_shape_snapping.cpp
 * @brief Workspace 4: Shape Recognition, Classification & Snap-to-Fit Controls
 * =========================================================================================
 */

#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/layer_manager.hpp"
#include "engine/ink_engine.hpp"
#include <imgui.h>

namespace Folio::V2 {

void RenderTabShapeSnapping(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw) {
    if (ImGui::BeginTabItem("4. Shape Snapping")) {
        if (gui.currentWorkspaceTab != 3) {
            gui.currentWorkspaceTab = 3;
            needsRedraw = true;
        }

        auto& liveEngine = layerManager.GetLiveEngine();
        auto config = liveEngine.GetConfig();
        bool configDirty = false;

        ImGui::TextColored(ImVec4(0.4f, 0.8f, 1.0f, 1.0f), "Geometric Shape Recognition & Snap-to-Fit Engine");

        ImGui::SeparatorText("Shapes & Fill");
        ImGui::Checkbox("Fill tool: tap inside a shape to fill it", &gui.fillTool);
        ImGui::Checkbox("Keep strokes on the canvas", &gui.keepShapes);
        static constexpr const char* kPatterns[] = { "Solid", "Dashed", "Dotted", "Dash-dot" };
        int pattern = static_cast<int>(layerManager.GetActiveStyle().pattern);
        bool shapeChanged = false;
        if (ImGui::Combo("Line pattern", &pattern, kPatterns, IM_ARRAYSIZE(kPatterns))) {
            layerManager.GetActiveStyle().pattern = static_cast<Folio::StrokePattern>(pattern);
            shapeChanged = true;
        }

        static constexpr const char* kFills[] = { "None", "Solid", "Hatch diagonal", "Hatch cross",
                                                  "Hatch horizontal", "Hatch vertical", "Dots",
                                                  "Linear gradient", "Radial gradient" };
        shapeChanged |= ImGui::Combo("Fill type", &gui.fillType, kFills, IM_ARRAYSIZE(kFills));
        shapeChanged |= ImGui::ColorEdit4("Fill colour", gui.fillColor, ImGuiColorEditFlags_AlphaBar);
        const auto type = static_cast<Folio::InfillType>(gui.fillType);
        const bool gradient = type == Folio::InfillType::LinearGradient || type == Folio::InfillType::RadialGradient;
        const bool hatch = type >= Folio::InfillType::HatchDiagonal && type <= Folio::InfillType::HatchDots;
        if (gradient) {
            shapeChanged |= ImGui::ColorEdit4("End colour", gui.fillColor2, ImGuiColorEditFlags_AlphaBar);
        }
        if (hatch) {
            shapeChanged |= ImGui::SliderFloat("Spacing (0 = auto)", &gui.fillSpacingMm, 0.0f, 15.0f, "%.1f mm");
            shapeChanged |= ImGui::SliderFloat("Line size (0 = auto)", &gui.fillLineWidthMm, 0.0f, 3.0f, "%.2f mm");
        }
        if (hatch || type == Folio::InfillType::LinearGradient) {
            shapeChanged |= ImGui::SliderFloat("Fill angle", &gui.fillAngleDeg, -90.0f, 90.0f, "%.0f deg");
        }
        shapeChanged |= ImGui::Checkbox("Leave crossed areas empty", &gui.fillEvenOdd);

        static constexpr const char* kKinds[] = { "Line", "Rectangle", "Rounded rectangle", "Ellipse", "Triangle",
                                                  "Right triangle", "Parallelogram", "Quadrilateral",
                                                  "Regular polygon", "Star", "Heart" };
        auto& shape = gui.newShape;
        int kind = static_cast<int>(shape.kind) - 1;
        if (ImGui::Combo("Shape", &kind, kKinds, IM_ARRAYSIZE(kKinds))) {
            shape.kind = static_cast<Folio::ShapeKind>(kind + 1);
            shapeChanged = true;
        }
        float width = static_cast<float>(shape.width), height = static_cast<float>(shape.height);
        float degrees = static_cast<float>(shape.rotationRad * 180.0 / 3.14159265358979323846);
        shapeChanged |= ImGui::SliderFloat("Width (mm)", &width, 2.0f, 150.0f, "%.0f");
        shapeChanged |= ImGui::SliderFloat("Height (mm)", &height, 2.0f, 150.0f, "%.0f");
        shapeChanged |= ImGui::SliderFloat("Rotation", &degrees, -180.0f, 180.0f, "%.0f deg");
        shape.width = width;
        shape.height = height;
        shape.rotationRad = degrees * 3.14159265358979323846 / 180.0;
        if (shape.kind == Folio::ShapeKind::RegularPolygon || shape.kind == Folio::ShapeKind::Star) {
            shapeChanged |= ImGui::SliderInt("Sides / points", &shape.sides, 3, 12);
        }
        if (shape.kind == Folio::ShapeKind::Star) {
            float ratio = static_cast<float>(shape.innerRatio);
            shapeChanged |= ImGui::SliderFloat("Inner ratio", &ratio, 0.1f, 0.9f, "%.2f");
            shape.innerRatio = ratio;
        }
        if (shape.kind == Folio::ShapeKind::RoundedRectangle) {
            float radius = static_cast<float>(shape.cornerRadiusMm);
            shapeChanged |= ImGui::SliderFloat("Corner radius (mm)", &radius, 0.0f, 30.0f, "%.0f");
            shape.cornerRadiusMm = radius;
        }
        shapeChanged |= ImGui::Checkbox("Filled", &gui.shapeFilled);
        ImGui::SameLine();
        shapeChanged |= ImGui::Checkbox("Outlined", &gui.shapeOutlined);
        if (ImGui::Button("Add shape", ImVec2(-1.0f, 32.0f))) {
            shape.center = layerManager.VisibleCanvasCenter();
            layerManager.AddShape(shape, gui.shapeFilled, gui.shapeOutlined);
            needsRedraw = true;
        } else if (shapeChanged) {
            layerManager.UpdateAddedShape(shape, gui.shapeFilled, gui.shapeOutlined);
            needsRedraw = true;
        }
        if (ImGui::Button("Clear canvas", ImVec2(-1.0f, 0.0f))) {
            layerManager.ClearDocument();
            needsRedraw = true;
        }

        // 1. Live Classification Card
        ImGui::SeparatorText("Live Geometric Classification");
        const auto& testPts = layerManager.IsLiveInkingActive() ? liveEngine.GetLiveModeledPoints() : layerManager.GetLastFinishedPoints();
        Folio::ShapeRecognitionResult shapeResult = Folio::InkEngine::RecognizeShape(testPts, config);

        const char* shapeName = "None / Freehand";
        ImVec4 badgeColor = ImVec4(0.6f, 0.6f, 0.6f, 1.0f);

        if (shapeResult.type != Folio::RecognizedShapeType::None) {
            shapeName = Folio::ShapeName(shapeResult.type);
            badgeColor = ImVec4(0.2f, 0.9f, 0.6f, 1.0f);
        }

        ImGui::Text("Detected Primitive: ");
        ImGui::SameLine();
        ImGui::TextColored(badgeColor, "%s", shapeName);

        ImGui::Text("Confidence Score:   %.1f%%", shapeResult.confidence * 100.0f);
        ImGui::ProgressBar(shapeResult.confidence, ImVec2(-1.0f, 16.0f));

        ImGui::Text("Loop Topology:      %s", shapeResult.isClosed ? "CLOSED LOOP" : "OPEN PATH");
        ImGui::Text("Synthetic Vertices: %zu", shapeResult.syntheticPoints.size());

        // One-Click Snap Action
        ImGui::Spacing();
        bool canSnap = (shapeResult.type != Folio::RecognizedShapeType::None && !shapeResult.syntheticPoints.empty());
        if (!canSnap) {
            ImGui::BeginDisabled();
        }
        if (ImGui::Button("Snap Current Stroke to Recognized Shape", ImVec2(-1.0f, 32.0f))) {
            layerManager.SetLastFinishedPoints(shapeResult.syntheticPoints);
            needsRedraw = true;
        }
        if (!canSnap) {
            ImGui::EndDisabled();
        }

        // 2. Gesture & Snapping Thresholds
        ImGui::SeparatorText("Snapping & Hold Gesture Tuning");
        configDirty |= ImGui::Checkbox("Enable Hold-to-Snap", &config.shapeSnapping.enableHoldToSnap);
        if (config.shapeSnapping.enableHoldToSnap) {
            configDirty |= ImGui::SliderFloat("Hold Dwell Duration (s)",
                                              &config.shapeSnapping.holdDwellDurationSec,
                                              0.1f, 2.0f, "%.2f s");
            configDirty |= ImGui::SliderFloat("Movement Threshold (mm)",
                                              &config.shapeSnapping.movementThresholdMm,
                                              0.2f, 5.0f, "%.2f mm");
        }

        ImGui::SeparatorText("Classification Geometry Thresholds");
        configDirty |= ImGui::SliderFloat("Loop Closure Gap (mm)",
                                          &config.shapeSnapping.loopClosureGapMm,
                                          1.0f, 40.0f, "%.1f mm");
        configDirty |= ImGui::SliderFloat("Line Straightness Ratio",
                                          &config.shapeSnapping.lineStraightnessRatio,
                                          0.005f, 0.15f, "%.3f");
        configDirty |= ImGui::SliderFloat("Circle Fit Ratio",
                                          &config.shapeSnapping.circleFitToleranceRatio,
                                          0.01f, 0.35f, "%.3f");
        configDirty |= ImGui::SliderFloat("Circle/Ellipse Snap Threshold",
                                          &config.shapeSnapping.circleAspectTolerance,
                                          0.05f, 0.50f, "%.2f");
        configDirty |= ImGui::SliderFloat("Ellipse Fit Ratio",
                                          &config.shapeSnapping.ellipseFitToleranceRatio,
                                          0.01f, 0.35f, "%.3f");
        configDirty |= ImGui::SliderFloat("Triangle Fit Ratio",
                                          &config.shapeSnapping.triangleFitToleranceRatio,
                                          0.01f, 0.25f, "%.3f");
        configDirty |= ImGui::SliderFloat("Square Fit Ratio",
                                          &config.shapeSnapping.squareFitToleranceRatio,
                                          0.01f, 0.25f, "%.3f");
        configDirty |= ImGui::SliderFloat("Rectangle Fit Ratio",
                                          &config.shapeSnapping.rectangleFitToleranceRatio,
                                          0.01f, 0.25f, "%.3f");
        configDirty |= ImGui::SliderFloat("Quad (Trap/Para) Fit Ratio",
                                          &config.shapeSnapping.quadFitToleranceRatio,
                                          0.01f, 0.25f, "%.3f");
        configDirty |= ImGui::SliderFloat("Rect 90° Angle Tolerance",
                                          &config.shapeSnapping.rectAngleToleranceDeg,
                                          5.0f, 35.0f, "%.1f°");
        configDirty |= ImGui::SliderFloat("Right Triangle Tolerance", &config.shapeSnapping.rightTriangleToleranceDeg,
                                          0.0f, 25.0f, "%.1f°");
        configDirty |= ImGui::SliderFloat("Pentagon Tolerance", &config.shapeSnapping.pentagonFitTolerance,
                                          0.0f, 0.30f, "%.3f");
        configDirty |= ImGui::SliderFloat("Star Tolerance", &config.shapeSnapping.starFitTolerance, 0.0f, 0.30f, "%.3f");
        configDirty |= ImGui::SliderFloat("Heart Tolerance", &config.shapeSnapping.heartFitTolerance, 0.0f, 0.30f, "%.3f");
        configDirty |= ImGui::SliderFloat("Axis Snap Angle (0=off)",
                                          &config.shapeSnapping.axisSnapAngleDeg,
                                          0.0f, 15.0f, "%.1f°");
        HelpTooltip("A shape tilted within this angle of a multiple of 45 degrees is straightened to it.");
        configDirty |= ImGui::SliderFloat("Winner Margin (Min Lead)",
                                          &config.shapeSnapping.winnerMarginRatio,
                                          0.0f, 0.30f, "%.2f");
        configDirty |= ImGui::SliderFloat("Polygon Corner Threshold (deg)",
                                          &config.shapeSnapping.polygonCornerAngleThresholdDeg,
                                          15.0f, 90.0f, "%.1f°");

        // 3. Visual Overlays
        ImGui::SeparatorText("Visual Diagnostic Overlays");
        ImGui::Checkbox("Show Fitted Synthetic Shape Primitive (Cyan-Green)", &gui.showRecognizedShapeOverlay);
        ImGui::Checkbox("Show Bounding Box & Centroid Marker", &gui.showShapeBoundingBox);

        // 4. Test Actions
        ImGui::SeparatorText("Actions & Tests");
        if (ImGui::Button("Re-Run Recognition")) {
            layerManager.ReplayRawStroke();
            needsRedraw = true;
        }

        if (configDirty) {
            liveEngine.SetConfig(config);
            if (!layerManager.IsLiveInkingActive()) {
                layerManager.ReplayRawStroke();
            }
            needsRedraw = true;
        }

        ImGui::EndTabItem();
    }
}

} // namespace Folio::V2
