/**
 * =========================================================================================
 * @file inspectorV2.0/ui/tabs/tab_shapes.cpp
 * @brief Premade shapes, fills and line patterns
 * =========================================================================================
 */

#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/layer_manager.hpp"
#include "engine/ink_engine.hpp"
#include <imgui.h>

namespace Folio::V2 {

void RenderTabShapes(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw) {
    if (gui.currentWorkspaceTab != 7) return;

    ImGui::SeparatorText("Shapes & Fill");
    if (ImGui::Checkbox("Paint bucket: tap an enclosed area", &gui.fillTool) && gui.fillTool) gui.moveTool = false;
    ImGui::SliderFloat("Bridge gaps up to", &gui.fillGapMm, 0.0f, 5.0f, "%.1f mm");
    ImGui::SliderFloat("Refuse areas over", &gui.fillMaxAreaCm2, 5.0f, 1000.0f, "%.0f cm2");
    if (!gui.fillStatus.empty()) ImGui::TextColored(ImVec4(1.0f, 0.82f, 0.2f, 1.0f), "%s", gui.fillStatus.c_str());
    if (ImGui::Checkbox("Move tool: drag a fill or a stroke", &gui.moveTool) && gui.moveTool) gui.fillTool = false;
    ImGui::Checkbox("Lock fills to their border strokes", &gui.lockFills);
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
}

} // namespace Folio::V2
