/**
 * =========================================================================================
 * @file inspectorV2.0/ui/inspector_gui.cpp
 * @brief Main GUI Dispatcher & Telemetry HUD for Inspector V2.0
 * =========================================================================================
 */

#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/layer_manager.hpp"
#include <imgui.h>
#include "engine/ink_engine.hpp"
#include <cmath>
#include <algorithm>

namespace Folio::V2 {

void InspectorGui::Render(LayerManager& layerManager, int fbWidth, int fbHeight, bool& needsRedraw, bool panelsOnly) {
    ImGuiIO& io = ImGui::GetIO();

    // Sync testbed mode: most tabs are single-stroke testbeds.
    // Brushes (5) and Materials (6) respect funBrushMultiStroke, Shapes (7) respects keepShapes.
    bool isArtworkTab = ((currentWorkspaceTab == 5 || currentWorkspaceTab == 6) && funBrushMultiStroke) ||
                        (currentWorkspaceTab == 7 && keepShapes) ||
                        (currentWorkspaceTab == 9 && vectorKeepStrokes) ||
                        currentWorkspaceTab == 10;
    if (currentWorkspaceTab != 7) fillTool = moveTool = false; // their switches are only visible there
    layerManager.SetTestbedMode(!isArtworkTab);
    layerManager.SetUseProRasterPipeline(currentWorkspaceTab == 6);

    {
        // Hosts with large fonts (tablets) need a panel that grows with them
        const float uiScale = std::max(1.0f, io.FontGlobalScale);
        const float height = std::min(680.0f * uiScale, io.DisplaySize.y - 100.0f);
        ImGui::SetNextWindowPos(ImVec2(20.0f, 20.0f * uiScale * uiScale), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(520.0f * uiScale, height), ImGuiCond_FirstUseEver);
        ImGui::Begin("Inspector V2.0 Controls", nullptr);

        const auto& telem = layerManager.GetStylusTelemetry();
        const float activeFps = (telem.displayFps > 0.0f) ? telem.displayFps : (io.Framerate > 0.0f ? io.Framerate : 120.0f);
        const float activeFrameLat = (telem.frameLatencyMs > 0.0f) ? telem.frameLatencyMs : (activeFps > 0.0f ? (1000.0f / activeFps) : 8.33f);
        ImGui::Text("FPS: %.1f (%.2f ms/frame)", activeFps, activeFrameLat);
        ImGui::Separator();

        auto& canvas = layerManager.GetCanvasState();

        // Global Quick Actions Toolbar
        if (ImGui::Button("Reset View")) {
            canvas.panX = 0.0f;
            canvas.panY = 0.0f;
            canvas.zoom = 1.0f;
            needsRedraw = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear Canvas (C)")) {
            layerManager.ClearDocument();
            needsRedraw = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Re-Run Modeler")) {
            layerManager.ReplayRawStroke();
            needsRedraw = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Inject Scribble")) {
            layerManager.InjectTestScribble();
            needsRedraw = true;
        }

        ImGui::Spacing();

        // Quick Inking Color Palette (sets active stroke color for both wet inking and document)
        ImGui::Text("Pen Color:");
        ImGui::SameLine();
        auto& activeStyle = layerManager.GetPen();
        static const struct { const char* label; ImVec4 col; Folio::ColorRgba rgba; } kPalette[] = {
            { "Blue##pen",   ImVec4(0.0f, 0.45f, 1.0f, 1.0f),  Folio::ColorRgba(0, 115, 255, 255) },
            { "White##pen",  ImVec4(1.0f, 1.0f, 1.0f, 1.0f),  Folio::ColorRgba(255, 255, 255, 255) },
            { "Black##pen",  ImVec4(0.12f, 0.12f, 0.12f, 1.0f),Folio::ColorRgba(25, 25, 25, 255) },
            { "Green##pen",  ImVec4(0.0f, 0.85f, 0.45f, 1.0f), Folio::ColorRgba(0, 220, 110, 255) },
            { "Red##pen",    ImVec4(1.0f, 0.25f, 0.25f, 1.0f), Folio::ColorRgba(255, 65, 65, 255) },
            { "Yellow##pen", ImVec4(1.0f, 0.85f, 0.15f, 1.0f), Folio::ColorRgba(255, 215, 40, 255) },
        };
        for (const auto& item : kPalette) {
            ImGui::PushStyleColor(ImGuiCol_Button, item.col);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(item.col.x * 1.15f, item.col.y * 1.15f, item.col.z * 1.15f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, item.col);
            if (ImGui::Button(item.label, ImVec2(24.0f, 20.0f))) {
                activeStyle.color = item.rgba;
                needsRedraw = true;
            }
            ImGui::PopStyleColor(3);
            ImGui::SameLine();
        }
        ImGui::NewLine();

        // Two rows of workspace buttons: a single tab bar needs scrolling to reach the last ones
        static constexpr struct { const char* label; int tab; } kWorkspaces[] = {
            {"Modeler", 0}, {"Width", 1}, {"Post-process", 2}, {"Shapes", 7}, {"Recognizer", 3},
            {"Brushes", 5}, {"AdvanceInk", 6}, {"Stroke Data", 8}, {"Vector", 9},
            {"Writing Test", 10},
        };
        constexpr int kPerRow = 5;
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        const float buttonWidth = (ImGui::GetContentRegionAvail().x - gap * (kPerRow - 1)) / kPerRow;
        ImGui::Separator();
        for (int i = 0; i < IM_ARRAYSIZE(kWorkspaces); ++i) {
            if (i % kPerRow != 0) ImGui::SameLine();
            const bool selected = currentWorkspaceTab == kWorkspaces[i].tab;
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  ImGui::GetStyleColorVec4(selected ? ImGuiCol_ButtonActive : ImGuiCol_FrameBg));
            if (ImGui::Button(kWorkspaces[i].label, ImVec2(buttonWidth, 0.0f)) && !selected) {
                currentWorkspaceTab = kWorkspaces[i].tab;
                needsRedraw = true;
            }
            ImGui::PopStyleColor();
        }
        ImGui::Separator();

        RenderTabModeler(*this, layerManager, needsRedraw);
        RenderTabDynamics(*this, layerManager, needsRedraw);
        RenderTabPostProcessing(*this, layerManager, needsRedraw);
        RenderTabShapes(*this, layerManager, needsRedraw);
        RenderTabShapeSnapping(*this, layerManager, needsRedraw);
        RenderTabFunBrushes(*this, layerManager, needsRedraw);
        RenderTabProStudio(*this, layerManager, needsRedraw);
        RenderTabStrokeData(*this, layerManager);
        RenderTabVector(*this, layerManager, needsRedraw);
        RenderTabWritingTest(*this, layerManager, needsRedraw);

        ImGui::End();
    }

    // Diagnostics overlays (Grid, Centerlines, Predictions, Key Vertices, Recognized Shapes)
    if (!panelsOnly) {
        RenderDiagnosticsOverlay(*this, layerManager, fbWidth, fbHeight);
        RenderVectorOverlay(*this, layerManager, fbWidth, fbHeight);
    }

    // Top-Right Live Stylus Telemetry HUD
    RenderTelemetryHud(layerManager, /*drawOpaqueBackdrop=*/panelsOnly);
}

void InspectorGui::RenderTelemetryHud(LayerManager& layerManager, bool drawOpaqueBackdrop,
                                      int* outX, int* outY, int* outW, int* outH) {
    ImGuiIO& io = ImGui::GetIO();

    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - 20.0f, 20.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.65f);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav;

    if (ImGui::Begin("Live Stylus Telemetry", nullptr, flags)) {
        const ImVec2 wPos  = ImGui::GetWindowPos();
        const ImVec2 wSize = ImGui::GetWindowSize();

        if (drawOpaqueBackdrop) {
            const auto& paper = layerManager.GetCanvasState().paperColor;
            ImGui::GetBackgroundDrawList()->AddRectFilled(
                ImVec2(wPos.x - 2.0f, wPos.y - 2.0f),
                ImVec2(wPos.x + wSize.x + 2.0f, wPos.y + wSize.y + 2.0f),
                IM_COL32(paper.r, paper.g, paper.b, 255)
            );
        }

        if (outX) *outX = static_cast<int>(wPos.x - 2.0f);
        if (outY) *outY = static_cast<int>(wPos.y - 2.0f);
        if (outW) *outW = static_cast<int>(wSize.x + 4.0f);
        if (outH) *outH = static_cast<int>(wSize.y + 4.0f);

        const auto& telem = layerManager.GetStylusTelemetry();
        ImGui::TextColored(ImVec4(0.2f, 0.8f, 1.0f, 1.0f), "PERFORMANCE");
        const float activeFps = (telem.displayFps > 0.0f) ? telem.displayFps : (io.Framerate > 0.0f ? io.Framerate : 120.0f);
        ImGui::Text("FPS:           %.1f", activeFps);
#if defined(__ANDROID__)
        // Last frame of the latest stroke. Scan-out and panel time after submit are not included.
        ImGui::Text("Pen to app:      %.1f ms", telem.deliveryMs);
        ImGui::Text("Queue wait:      %.1f ms", telem.queueMs);
        ImGui::Text("Stroke modeling: %.2f ms", telem.ingestMs);
        ImGui::Text("Draw:            %.2f ms", telem.engineDrawMs);
        ImGui::Text("Pen to submit:   %.1f ms", telem.inputToSwapMs);
#else
        if (telem.inputToSwapMs > 0.0f) {
            ImGui::Text("Input-to-Swap: %.2f ms", telem.inputToSwapMs);
        } else {
            ImGui::Text("Input-to-Swap: -- ms");
        }
        ImGui::Text("Engine Draw:   %.2f ms", telem.engineDrawMs);
        ImGui::Text("Swap Wait:     %.2f ms", telem.swapWaitMs);
#endif
        if (telem.sampleRateHz > 0.0f) {
            ImGui::Text("Sample Rate:   %.0f Hz", telem.sampleRateHz);
        } else {
            ImGui::Text("Sample Rate:   -- Hz");
        }

        // Live while drawing: this panel is the one part of the UI redrawn mid-stroke
        if (currentWorkspaceTab == 3) {
            auto& engine = layerManager.GetLiveEngine();
            const auto& points = layerManager.IsLiveInkingActive() ? engine.GetLiveModeledPoints()
                                                                   : layerManager.GetLastFinishedPoints();
            const auto config = engine.GetConfig();
            const auto shape = Folio::InkEngine::RecognizeShape(points, config);

            // The same two measurements the recognizer makes before it looks at shapes
            float length = 0.0f, chord = 0.0f;
            for (size_t i = 1; i < points.size(); ++i) {
                length += static_cast<float>(std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y));
            }
            if (points.size() > 1) {
                chord = static_cast<float>(std::hypot(points.back().x - points.front().x,
                                                      points.back().y - points.front().y));
            }
            const auto& snap = config.shapeSnapping;
            const float closeGap = std::max(snap.loopClosureGapMm, length * 0.10f);
            const bool closed = chord <= closeGap && length > snap.loopClosureGapMm * 2.0f;
            const float excess = chord > 1e-4f ? (length - chord) / chord : 0.0f;

            ImGui::Separator();
            ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.7f, 1.0f), "LIVE SHAPE");
            ImGui::Text("Detected:   %-14s %3.0f%%", Folio::ShapeName(shape.type), shape.confidence * 100.0f);
            ImGui::Text("Path/chord: %6.1f / %6.1f mm", length, chord);
            ImGui::TextColored(excess <= snap.lineStraightnessRatio ? ImVec4(0.4f, 1.0f, 0.4f, 1.0f)
                                                                    : ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
                               "Extra path: %5.1f%% (line <= %.1f%%)", excess * 100.0f,
                               snap.lineStraightnessRatio * 100.0f);
            ImGui::Text("End gap:    %5.1f mm (%s)", chord, closed ? "CLOSED loop" : "open");
        }

        ImGui::Separator();
        ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.2f, 1.0f), "STYLUS / INPUT");
        ImGui::Text("Screen Pos:    (%.1f, %.1f)", telem.screenX, telem.screenY);
        ImGui::Text("World Pos:     (%.1f, %.1f)", telem.worldX, telem.worldY);
        ImGui::Text("Pressure:      %.3f", telem.pressure);
        ImGui::ProgressBar(telem.pressure, ImVec2(-1.0f, 12.0f), "");

        const float tiltXDeg = telem.tiltX * 57.2957795f;
        const float tiltYDeg = telem.tiltY * 57.2957795f;
        ImGui::Text("Tilt:          (%.1f°, %.1f°)", tiltXDeg, tiltYDeg);

        ImGui::End();
    }
}

} // namespace Folio::V2
