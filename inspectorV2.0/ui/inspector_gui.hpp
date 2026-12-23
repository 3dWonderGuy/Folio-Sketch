#pragma once
/**
 * =========================================================================================
 * @file inspectorV2.0/ui/inspector_gui.hpp
 * @brief Dear ImGui HUD, Workspaces, and Diagnostic Controls for Inspector V2.0
 * =========================================================================================
 */

#include "core/shape_geometry.hpp"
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
    bool keepShapes        = true;                               ///< Do not clear the canvas on each stroke
    float fillColor[4]     = { 0.0f, 0.47f, 0.83f, 0.45f };
    bool shapeFilled       = true;
    bool shapeOutlined     = true;
    Folio::ShapeDefinition newShape{ .kind = Folio::ShapeKind::Star, .width = 40.0, .height = 40.0 };
    [[nodiscard]] Folio::ColorRgba FillColor() const noexcept {
        const auto byte = [](float v) { return static_cast<uint8_t>(v * 255.0f + 0.5f); };
        return Folio::ColorRgba(byte(fillColor[0]), byte(fillColor[1]), byte(fillColor[2]), byte(fillColor[3]));
    }

    // Workspace & theme selection
    int currentWorkspaceTab       = 0; // 0: Modeler, 1: Width & Dynamics, 2: Post-Processing, 3: Shape Snapping, 4: Canvas & Document, 5: Brush Studio (Cahier), 6: Pro Studio (Raster & Materials)
    int canvasThemePreset         = 0; // 0: Dark Charcoal Grid (#171A1F), 1: AMOLED Black, 2: Blueprint Blue, 3: Light Paper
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
void RenderTabShapeSnapping(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabCanvas(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabFunBrushes(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabProStudio(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw);
void RenderTabStrokeData(LayerManager& layerManager);
void RenderStrokeGraphs(LayerManager& layerManager, bool& needsRedraw);

// Canvas overlay rendering (implemented in inspectorV2.0/ui/diagnostics_overlay.cpp)
void RenderDiagnosticsOverlay(const InspectorGui& gui, LayerManager& layerManager, int fbWidth, int fbHeight, bool drawBackgroundGrid = true);

} // namespace Folio::V2
