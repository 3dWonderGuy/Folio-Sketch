/**
 * =========================================================================================
 * @file inspectorV2.0/ui/tabs/tab_stroke_data.cpp
 * @brief Raw vs modeled graphs (shown in the Width tab) and the Workspace 8 data export
 * =========================================================================================
 */

#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/layer_manager.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace Folio::V2 {
namespace {

constexpr ImU32 kRawColor   = IM_COL32(255, 90, 90, 255);
constexpr ImU32 kModelColor = IM_COL32(255, 215, 40, 255);
constexpr ImU32 kGuideColor = IM_COL32(120, 160, 200, 140);
constexpr float kRadToDeg   = 57.2957795f;

#if defined(__ANDROID__)
constexpr const char* kExportLabel = "Save last stroke data";
constexpr const char* kExportDone  = "Saved %zu characters on the device.";
#else
constexpr const char* kExportLabel = "Copy last stroke data";
constexpr const char* kExportDone  = "Copied %zu characters to the clipboard.";
#endif

/// One line on a graph: x = seconds since pen down, y = value
struct Series {
    const char* name;
    ImU32 color;
    std::vector<ImVec2> points;
};

float ValueAt(const std::vector<ImVec2>& points, float t) {
    const auto it = std::lower_bound(points.begin(), points.end(), t,
                                     [](const ImVec2& p, float x) { return p.x < x; });
    return it == points.end() ? points.back().y : it->y;
}

void Graph(const char* title, const char* unit, float duration,
           const std::vector<Series>& series, const std::vector<float>& guides = {}) {
    ImGui::SeparatorText(title);

    float top = 0.0f;
    for (const auto& s : series) {
        for (const auto& p : s.points) top = std::max(top, p.y);
    }
    for (const float g : guides) top = std::max(top, g);
    top = top > 0.0f ? top * 1.1f : 1.0f;

    const ImVec2 size(std::max(100.0f, ImGui::GetContentRegionAvail().x), 110.0f);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);
    ImGui::PushID(title);
    ImGui::InvisibleButton("graph", size);
    ImGui::PopID();

    const auto toScreen = [&](float t, float v) {
        return ImVec2(p0.x + t / duration * size.x, p1.y - v / top * size.y);
    };

    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, 90));
    for (const float g : guides) {
        draw->AddLine(toScreen(0.0f, g), toScreen(duration, g), kGuideColor);
    }
    for (const auto& s : series) {
        for (size_t i = 1; i < s.points.size(); ++i) {
            draw->AddLine(toScreen(s.points[i - 1].x, s.points[i - 1].y),
                          toScreen(s.points[i].x, s.points[i].y), s.color, 1.5f);
        }
    }

    char label[32];
    std::snprintf(label, sizeof(label), "%.2f %s", top, unit);
    draw->AddText(ImVec2(p0.x + 4.0f, p0.y + 2.0f), kGuideColor, label);

    if (ImGui::IsItemHovered()) {
        const float x = ImGui::GetIO().MousePos.x;
        const float t = std::clamp((x - p0.x) / size.x, 0.0f, 1.0f) * duration;
        draw->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), IM_COL32(255, 255, 255, 90));
        ImGui::BeginTooltip();
        ImGui::Text("t = %.0f ms", t * 1000.0f);
        for (const auto& s : series) {
            if (!s.points.empty()) ImGui::Text("%s: %.3f %s", s.name, ValueAt(s.points, t), unit);
        }
        ImGui::EndTooltip();
    }

    for (const auto& s : series) {
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(s.color), "%s", s.name);
        ImGui::SameLine();
    }
    ImGui::NewLine();
}

} // namespace

void RenderStrokeGraphs(LayerManager& layerManager, bool& needsRedraw) {
    if (!ImGui::CollapsingHeader("Stroke Graphs (last stroke)", ImGuiTreeNodeFlags_DefaultOpen)) return;

    const auto& raw = layerManager.GetGraphRawSamples();
    const auto& modeled = layerManager.GetLastRawModeledPoints();
    const auto& finished = layerManager.GetLastFinishedPoints();

    if (raw.size() < 2 || modeled.size() < 2) {
        ImGui::TextWrapped("Draw a stroke. Its data appears here when you lift the pen.");
        if (!layerManager.GetLiveEngine().GetConfig().postProcessing.keepRawPoints) {
            ImGui::TextWrapped("The graphs need \"Keep Pre-Clean-Up Points\" (Post-process tab) to be on.");
        }
        return;
    }

    const double start = raw.front().timestampSec;
    const auto since = [start](double timeSec) { return static_cast<float>(timeSec - start); };

    Series interval{ "time between events", kRawColor, {} };
    Series rawSpeed{ "raw", kRawColor, {} }, rawPressure{ "raw", kRawColor, {} }, rawTilt{ "raw", kRawColor, {} };
    Series speed{ "modeled + filtered", kModelColor, {} }, pressure{ "modeled", kModelColor, {} };
    Series tilt{ "modeled", kModelColor, {} };
    Series liveWidth{ "while drawing", kModelColor, {} }, finalWidth{ "after pen up", IM_COL32(80, 220, 140, 255), {} };

    float length = 0.0f, minGap = 1e9f, maxGap = 0.0f;
    for (size_t i = 0; i < raw.size(); ++i) {
        const float t = since(raw[i].timestampSec);
        rawPressure.points.emplace_back(t, raw[i].pressure);
        rawTilt.points.emplace_back(t, std::hypot(raw[i].tiltX, raw[i].tiltY) * kRadToDeg);
        if (i == 0) continue;

        const float step = static_cast<float>(std::hypot(raw[i].x - raw[i - 1].x, raw[i].y - raw[i - 1].y));
        const float gap = static_cast<float>(raw[i].timestampSec - raw[i - 1].timestampSec);
        length += step;
        minGap = std::min(minGap, gap * 1000.0f);
        maxGap = std::max(maxGap, gap * 1000.0f);
        interval.points.emplace_back(t, gap * 1000.0f);
        if (gap > 0.0f) rawSpeed.points.emplace_back(t, step / gap);
    }
    for (const auto& p : modeled) {
        const float t = since(p.timestampSec);
        speed.points.emplace_back(t, p.speed);
        pressure.points.emplace_back(t, p.pressure);
        tilt.points.emplace_back(t, std::hypot(p.tiltX, p.tiltY) * kRadToDeg);
        liveWidth.points.emplace_back(t, p.r * 2.0f);
    }
    for (const auto& p : finished) {
        finalWidth.points.emplace_back(since(p.timestampSec), p.r * 2.0f);
    }

    const float duration = std::max({ since(raw.back().timestampSec), since(modeled.back().timestampSec), 0.001f });

    ImGui::Text("%.0f ms, %.1f mm, %zu events -> %zu modeled points", duration * 1000.0f, length,
                raw.size(), modeled.size());
    ImGui::Text("Event interval: %.1f to %.1f ms (average %.1f)", minGap, maxGap,
                since(raw.back().timestampSec) * 1000.0f / static_cast<float>(raw.size() - 1));
    if (ImGui::Button("Re-run this stroke with current settings")) {
        layerManager.ReplayRawStroke();
        needsRedraw = true;
    }

    const auto& dyn = layerManager.GetLiveEngine().GetConfig().dynamics;
    const float zoom = std::max(0.001f, layerManager.GetCanvasState().zoom);

    Graph("Speed (guide lines: thinning starts / is full)", "mm/s", duration, { rawSpeed, speed },
          { dyn.velocityDeadzoneSpeed / zoom, dyn.velocityThinningMaxSpeed / zoom });
    Graph("Width", "mm", duration, { liveWidth, finalWidth });
    Graph("Event interval (flat = steady timestamps)", "ms", duration, { interval });
    Graph("Pressure", "", duration, { rawPressure, pressure });
    Graph("Tilt", "deg", duration, { rawTilt, tilt });

}

namespace {

template <typename... Args>
void AppendLine(std::string& out, const char* format, Args... args) {
    char line[320];
    std::snprintf(line, sizeof(line), format, args...);
    out += line;
    out += '\n';
}

/// Current settings plus the last stroke, as plain text to paste into a chat or a bug report
std::string BuildStrokeReport(LayerManager& layerManager) {
    const auto& raw = layerManager.GetGraphRawSamples();
    const auto& modeled = layerManager.GetLastRawModeledPoints();
    const auto& config = layerManager.GetLiveEngine().GetConfig();
    const auto& style = layerManager.GetPen();
    const auto& canvas = layerManager.GetCanvasState();
    const auto& d = config.dynamics;

    std::string out = "Folio stroke report (units: mm, ms, mm/s, deg). Settings are those at copy time.\n";
    AppendLine(out, "view: zoom=%.2f pxPerMm=%.2f", canvas.zoom, canvas.pxPerMm);
    AppendLine(out, "style: baseWidth=%.2f pressure=%d velocity=%d", style.widthMm,
               d.usePressure && style.usePressure, d.useVelocity && style.useVelocity);
    AppendLine(out, "thinning: start=%.0f full=%.0f minRatio=%.2f filterMs=%.0f thinMm=%.1f recoverMm=%.1f",
               d.velocityDeadzoneSpeed, d.velocityThinningMaxSpeed, d.velocityMinWidthRatio,
               d.speedSmoothingMs, d.thinningDistanceMm, d.recoveryDistanceMm);
    AppendLine(out, "physics: spring=%.6f drag=%.1f outputHz=%.0f normalProjection=%d restLimitMs=%.0f restRadius=%.3f",
               config.physics.springMassConstant, config.physics.dragConstant,
               config.physics.minOutputRateHz, config.physics.useStrokeNormalProjection,
               config.physics.restTimeLimitMs, config.physics.restRadiusMm);
    AppendLine(out, "filters: wobble=%d loopMitigation=%d loopSpeed=%.0f..%.0f loopStrength=%.2f..%.2f",
               config.filters.enableWobble, config.filters.enableLoopMitigation,
               config.filters.loopSpeedLowerBound, config.filters.loopSpeedUpperBound,
               config.filters.loopStrengthAtLowerSpeed, config.filters.loopStrengthAtUpperSpeed);

    const double start = raw.front().timestampSec;

    AppendLine(out, "\nRAW %zu events: t,x,y,pressure,tiltX,tiltY", raw.size());
    for (const auto& p : raw) {
        AppendLine(out, "%.2f,%.3f,%.3f,%.3f,%.1f,%.1f", (p.timestampSec - start) * 1000.0, p.x, p.y,
                   p.pressure, p.tiltX * kRadToDeg, p.tiltY * kRadToDeg);
    }

    AppendLine(out, "\nMODELED %zu points: t,x,y,speed,width", modeled.size());
    for (const auto& p : modeled) {
        AppendLine(out, "%.2f,%.3f,%.3f,%.1f,%.3f", (p.timestampSec - start) * 1000.0, p.x, p.y,
                   p.speed, p.r * 2.0f);
    }
    return out;
}

} // namespace

void RenderTabStrokeData(InspectorGui& gui, LayerManager& layerManager) {
    if (gui.currentWorkspaceTab != 8) return;

    const auto& raw = layerManager.GetGraphRawSamples();
    if (raw.size() < 2) {
        ImGui::TextWrapped("Draw a stroke, then copy its data here.");
    } else {
        static size_t copiedChars = 0;
        if (ImGui::Button(kExportLabel)) {
            const std::string report = BuildStrokeReport(layerManager);
#if defined(__ANDROID__)
            // No system clipboard without an SDL window: save it for `adb exec-out run-as <package> cat files/...`
            std::FILE* file = std::fopen("/data/data/org.foliosketch.inspector/files/stroke_report.txt", "w");
            copiedChars = file ? std::fwrite(report.data(), 1, report.size(), file) : 0;
            if (file) std::fclose(file);
#else
            ImGui::SetClipboardText(report.c_str());
            copiedChars = report.size();
#endif
        }
        ImGui::Text("Last stroke: %zu events", raw.size());
        if (copiedChars > 0) ImGui::Text(kExportDone, copiedChars);
    }
}

} // namespace Folio::V2
