#pragma once
#include <string>
/**
 * =========================================================================================
 * @file inspectorV2.0/ui/inspector_gui.hpp
 * @brief Dear ImGui HUD, Workspaces, and Diagnostic Controls for Inspector V2.0
 * =========================================================================================
 */

#include "core/shape_geometry.hpp"
#include "pipelines/vector/ink_path.hpp"
#include <vector>
#include <imgui.h>

namespace Folio::V2 {

class LayerManager;

struct InspectorGui {
    // 1. Modeler live diagnostic toggles
    bool showRawPolyline          = true;
    bool showRawCrosshairs        = true;
    bool showRawPoints            = false;
    bool showModeledCenterline    = true;
    bool showKalmanPrediction     = true;
    bool showRadiusDiscs          = false;
    bool showSolidMeshInModeler   = false;

    // Simulation / Experiment latency injection (affects live inking dispatch across all tabs)
    float simulatedLatencyMs      = 0.0f;

    // 2. Post-processing toggles
    bool showRdpOriginalPoints    = true;
    bool showRdpKeyVertices       = true;

    // 3. Shape recognition overlays
    bool showRecognizedShapeOverlay = true;
    bool showShapeBoundingBox       = true;

    // Shapes and fill (tab 4)
    bool fillTool          = false;                              ///< A tap fills instead of drawing
    bool moveTool          = false;                              ///< A drag moves a fill or a stroke
    bool lockFills         = false;                              ///< A fill and its border strokes move together
    float fillGapMm        = 1.5f;                               ///< Openings the paint does not leak through
    float fillMaxAreaCm2   = 300.0f;                             ///< This app refuses larger areas
    std::string fillStatus;                                      ///< What the last tap did
    bool keepShapes        = true;                               ///< Do not clear the canvas on each stroke
    float fillColor[4]     = { 0.0f, 0.47f, 0.83f, 0.45f };
    bool shapeFilled       = true;
    bool shapeOutlined     = true;
    Folio::ShapeDefinition newShape{ .kind = Folio::ShapeKind::Star, .width = 40.0, .height = 40.0 };
    float fillColor2[4]    = { 1.0f, 0.77f, 0.2f, 0.45f };     ///< Gradient end
    int   fillType         = 1;                                  ///< Folio::InfillType, 0 = none
    float fillSpacingMm    = 0.0f;                               ///< 0 = automatic
    float fillLineWidthMm  = 0.0f;
    float fillAngleDeg     = 0.0f;
    bool  fillEvenOdd      = false;
    [[nodiscard]] Folio::InfillStyle FillStyle() const noexcept {
        const auto rgba = [](const float* c) {
            const auto byte = [](float v) { return static_cast<uint8_t>(v * 255.0f + 0.5f); };
            return Folio::ColorRgba(byte(c[0]), byte(c[1]), byte(c[2]), byte(c[3]));
        };
        Folio::InfillStyle style;
        style.type = static_cast<Folio::InfillType>(fillType);
        style.color = rgba(fillColor);
        style.color2 = rgba(fillColor2);
        style.spacingMm = fillSpacingMm;
        style.lineWidthMm = fillLineWidthMm;
        style.angleDeg = fillAngleDeg;
        style.evenOdd = fillEvenOdd;
        return style;
    }

    // Vector export (tab 9)
    bool vectorShowFill    = true;                               ///< The outline filled in, as a viewer shows it
    bool vectorShowEdge    = true;
    bool vectorShowPoints  = false;
    bool vectorKeepStrokes = true;                               ///< Do not clear the canvas on each stroke
    int  vectorPenTip      = 0;                                  ///< Folio::CapType
    Folio::InkPath vectorOutline;                                ///< Of the last stroke; rebuilt while the tab is open

    // Workspace & theme selection
    int currentWorkspaceTab       = 0; // 0: Modeler, 1: Width & Dynamics, 2: Post-Processing, 3: Shape Snapping, 5: Brush Studio (Cahier), 6: Pro Studio (Raster & Materials), 7: Shapes & Fill, 8: Stroke Data, 9: Vector export, 10: Writing Test
    bool funBrushMultiStroke      = true; // Allow multi-stroke drawing while in Brush Studio / Pro Studio tabs

    std::vector<float> arcLengthPlotSamples;

    /// panelsOnly skips the canvas overlays: used to refresh the windows while a stroke is being drawn
    void Render(LayerManager& layerManager, int fbWidth, int fbHeight, bool& needsRedraw, bool panelsOnly = false);
    void RenderTelemetryHud(LayerManager& layerManager, bool drawOpaqueBackdrop = false,
                            int* outX = nullptr, int* outY = nullptr, int* outW = nullptr, int* outH = nullptr);
};

// Shared hover tooltip helper for explaining options physically
inline void HelpTooltip(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_None)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

// Internal tab renderers (implemented in inspectorV2.0/ui/tabs/)
void RenderTabModeler(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabDynamics(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabPostProcessing(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabShapes(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabShapeSnapping(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabFunBrushes(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabProStudio(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabStrokeData(InspectorGui& gui, LayerManager& layerManager);
void RenderTabVector(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabWritingTest(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderStrokeGraphs(LayerManager& layerManager, bool& needsRedraw);

// Canvas overlay rendering (implemented in inspectorV2.0/ui/diagnostics_overlay.cpp)
void RenderDiagnosticsOverlay(const InspectorGui& gui, LayerManager& layerManager, int fbWidth, int fbHeight);
/// The exported outline of the last stroke (implemented in tabs/tab_vector.cpp)
void RenderVectorOverlay(const InspectorGui& gui, const LayerManager& layerManager, int fbWidth, int fbHeight);

} // namespace Folio::V2
