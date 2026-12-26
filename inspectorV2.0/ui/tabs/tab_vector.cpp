/**
 * =========================================================================================
 * @file inspectorV2.0/ui/tabs/tab_vector.cpp
 * @brief Workspace 9: the outline a stroke is exported as, drawn over the ink on the canvas
 * =========================================================================================
 */

#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/layer_manager.hpp"
#include <imgui.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace Folio::V2 {
namespace {

#if defined(__ANDROID__)
constexpr const char* kExportLabel = "Save page as SVG";
constexpr const char* kExportDone  = "Saved %zu characters on the device.";
#else
constexpr const char* kExportLabel = "Copy page as SVG";
constexpr const char* kExportDone  = "Copied %zu characters to the clipboard.";
#endif

// ImGui may only be able to address 65,536 corners in one list, so what is drawn is limited
constexpr size_t kMaxFillSpans  = 6000;
constexpr size_t kMaxEdgePoints = 4000;

/// Painting-brush strokes, bucket fills and shapes without a border have no outline
bool HasOutline(const DocumentStroke& stroke) {
    return !stroke.points.empty() && !stroke.isRasterStroke && !stroke.isFillObject && !stroke.hideOutline;
}

const DocumentStroke* LastOutlinedStroke(const LayerManager& layerManager) {
    const auto& strokes = layerManager.GetDocumentStrokes();
    const auto it = std::find_if(strokes.rbegin(), strokes.rend(), HasOutline);
    return it == strokes.rend() ? nullptr : &*it;
}

/// The brush of a stroke, with its dashes or dots
Folio::Brush BrushOf(const DocumentStroke& stroke) {
    Folio::Brush brush = stroke.recipe;
    if (stroke.pattern != Folio::StrokePattern::Solid) brush.pattern = stroke.pattern;
    return brush;
}

/// printf into the end of a string
template <typename... Args>
void Append(std::string& out, const char* format, Args... args) {
    char text[512];
    std::snprintf(text, sizeof(text), format, args...);
    out += text;
}

/// A fill as SVG: areas and gradients as shapes, hatches and dots as lines with round ends.
/// `index` makes the name of the gradient unique.
void AppendFill(std::string& svg, const DocumentStroke& stroke, size_t index) {
    const Folio::InfillStyle& style = stroke.fill;
    Folio::FillGeometry geometry;
    if (!Folio::BuildFill(stroke.fillLoop, style, geometry, 0.0, stroke.fillHoles)) return;
    const Folio::ColorRgba c = style.color, c2 = style.color2;

    // Hatches and dots. One path, so crossing lines do not get darker. A line of no length is a dot.
    if (!geometry.lines.empty()) {
        Append(svg, "<path fill=\"none\" stroke=\"#%02x%02x%02x\" stroke-opacity=\"%.3f\" stroke-width=\"%.3f\" stroke-linecap=\"round\" d=\"",
               c.r, c.g, c.b, geometry.lineOpacity, geometry.lines[0].radii.x * 2.0f);
        for (const auto& line : geometry.lines) {
            Append(svg, "M%.2f,%.2f L%.2f,%.2f ", line.pointA.x, line.pointA.y, line.pointB.x, line.pointB.y);
        }
        svg += "\"/>\n";
        return;
    }

    const bool radial = style.type == Folio::InfillType::RadialGradient;
    if (radial || style.type == Folio::InfillType::LinearGradient) {
        const auto [start, end] = Folio::GetGradientLine(stroke.fillLoop, style);
        const char* name = radial ? "radialGradient" : "linearGradient";
        Append(svg, "<%s id=\"fill%zu\" gradientUnits=\"userSpaceOnUse\" ", name, index);
        if (radial) {
            Append(svg, "cx=\"%.2f\" cy=\"%.2f\" r=\"%.2f\">", start.x, start.y, end.x - start.x);
        } else {
            Append(svg, "x1=\"%.2f\" y1=\"%.2f\" x2=\"%.2f\" y2=\"%.2f\">", start.x, start.y, end.x, end.y);
        }
        Append(svg, "<stop offset=\"0\" stop-color=\"#%02x%02x%02x\" stop-opacity=\"%.3f\"/>", c.r, c.g, c.b, c.a / 255.0);
        Append(svg, "<stop offset=\"1\" stop-color=\"#%02x%02x%02x\" stop-opacity=\"%.3f\"/></%s>\n", c2.r, c2.g, c2.b, c2.a / 255.0, name);
        Append(svg, "<path fill=\"url(#fill%zu)\"", index);
    } else {
        Append(svg, "<path fill=\"#%02x%02x%02x\" fill-opacity=\"%.3f\"", c.r, c.g, c.b, c.a / 255.0);
    }
    Append(svg, " fill-rule=\"%s\" d=\"", style.evenOdd ? "evenodd" : "nonzero");
    const auto addLoop = [&](const std::vector<Folio::Point2D>& loop) {
        for (size_t i = 0; i < loop.size(); ++i) Append(svg, "%c%.2f,%.2f ", i == 0 ? 'M' : 'L', loop[i].x, loop[i].y);
        svg += "Z ";
    };
    addLoop(stroke.fillLoop);
    for (const auto& hole : stroke.fillHoles) addLoop(hole);
    svg += "\"/>\n";
}

/// A stroke as SVG: a group for the stroke, in it a group for each layer, in that a path for each colour
void AppendStroke(std::string& svg, const DocumentStroke& stroke, const Folio::InkingConfig& config, int penTip) {
    Append(svg, "<g fill-rule=\"nonzero\" opacity=\"%.3f\">\n", stroke.recipe.opacity);
    for (const auto& layer : Folio::InkEngine::BuildBrushOutlineLayers(stroke.points, BrushOf(stroke), &config,
                                                                       static_cast<Folio::CapType>(penTip))) {
        const char* blend = layer.blend == Folio::CoatBlendMode::Multiply ? " style=\"mix-blend-mode:multiply\""
                            : layer.blend == Folio::CoatBlendMode::Add    ? " style=\"mix-blend-mode:plus-lighter\""
                                                                          : "";
        Append(svg, "<g opacity=\"%.3f\"%s>\n", layer.opacity, blend);
        for (const auto& part : layer.parts) {
            Append(svg, "<path fill=\"#%02x%02x%02x\" d=\"", part.color.r, part.color.g, part.color.b);
            svg += part.path.toSvgPath() + "\"/>\n";
        }
        svg += "</g>\n";
    }
    svg += "</g>\n";
}

/// The whole page as one SVG file, in millimetres
std::string BuildSvg(const LayerManager& layerManager, const Folio::InkingConfig& config, int penTip) {
    std::string body;
    Folio::BoundingBox2D box(1e18, 1e18, -1e18, -1e18);
    const auto include = [&](double x0, double y0, double x1, double y1) {
        box = {std::min(box.x0, x0), std::min(box.y0, y0), std::max(box.x1, x1), std::max(box.y1, y1)};
    };
    const auto& strokes = layerManager.GetDocumentStrokes();
    for (size_t i = 0; i < strokes.size(); ++i) {
        const auto& stroke = strokes[i];
        // The fill lies under the line, as on screen
        if (!stroke.fillLoop.empty()) {
            AppendFill(body, stroke, i);
            for (const auto& p : stroke.fillLoop) include(p.x, p.y, p.x, p.y);
        }
        if (!HasOutline(stroke)) continue;
        AppendStroke(body, stroke, config, penTip);
        const auto b = Folio::InkEngine::ComputeBrushBounds(stroke.points, BrushOf(stroke), &config);
        include(b.x0, b.y0, b.x1, b.y1);
    }
    if (body.empty()) return {};
    std::string svg;
    Append(svg, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%.2fmm\" height=\"%.2fmm\" viewBox=\"%.2f %.2f %.2f %.2f\">\n",
           box.width(), box.height(), box.x0, box.y0, box.width(), box.height());
    return svg + body + "</svg>\n";
}

/// The loops of an outline as screen points. Curves become 8 straight pieces.
std::vector<std::vector<ImVec2>> ToScreenLoops(const Folio::InkPath& path, const CanvasState& canvas, ImVec2 fbScale) {
    std::vector<std::vector<ImVec2>> loops;
    const auto& points = path.points();
    const auto toScreen = [&](double x, double y) {
        return ImVec2((static_cast<float>(x) * canvas.Scale() + canvas.panX) / fbScale.x,
                      (static_cast<float>(y) * canvas.Scale() + canvas.panY) / fbScale.y);
    };
    size_t i = 0;
    for (const Folio::PathVerb verb : path.verbs()) {
        switch (verb) {
            case Folio::PathVerb::MoveTo:
                loops.emplace_back();
                [[fallthrough]];
            case Folio::PathVerb::LineTo:
                loops.back().push_back(toScreen(points[i].x, points[i].y));
                ++i;
                break;
            case Folio::PathVerb::CubicTo: {
                const auto a = points[i - 1], b = points[i], c = points[i + 1], d = points[i + 2];
                for (int k = 1; k <= 8; ++k) {
                    const double t = k / 8.0, u = 1.0 - t;
                    const double wa = u * u * u, wb = 3 * u * u * t, wc = 3 * u * t * t, wd = t * t * t;
                    loops.back().push_back(toScreen(wa * a.x + wb * b.x + wc * c.x + wd * d.x,
                                                    wa * a.y + wb * b.y + wc * c.y + wd * d.y));
                }
                i += 3;
                break;
            }
            case Folio::PathVerb::Close:
                break;
        }
    }
    return loops;
}

struct Span { float x0, x1, y; };

/// Fills the loops the way an SVG viewer does (non-zero rule), as horizontal strips of `step` pixels
std::vector<Span> FillSpans(const std::vector<std::vector<ImVec2>>& loops, ImVec2 screen, float step) {
    struct Crossing { float x; int direction; };
    std::vector<std::vector<Crossing>> rows(static_cast<size_t>(screen.y / step) + 1);

    // Where every edge crosses the middle of every strip
    for (const auto& loop : loops) {
        for (size_t i = 0; i < loop.size(); ++i) {
            ImVec2 a = loop[i], b = loop[(i + 1) % loop.size()];
            const int direction = a.y < b.y ? 1 : -1;
            if (a.y > b.y) std::swap(a, b);
            const int first = static_cast<int>(std::ceil(std::clamp(a.y, 0.0f, screen.y) / step - 0.5f));
            for (int row = std::max(0, first); row < static_cast<int>(rows.size()); ++row) {
                const float y = (static_cast<float>(row) + 0.5f) * step;
                if (y >= b.y) break;
                if (y >= a.y) rows[row].push_back({a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x), direction});
            }
        }
    }

    // Ink is wherever the outline has gone around at least once
    std::vector<Span> spans;
    for (size_t row = 0; row < rows.size(); ++row) {
        auto& crossings = rows[row];
        std::sort(crossings.begin(), crossings.end(), [](const Crossing& a, const Crossing& b) { return a.x < b.x; });
        int around = 0;
        float start = 0.0f;
        for (const Crossing& c : crossings) {
            if (around == 0) start = c.x;
            around += c.direction;
            const float x0 = std::max(start, 0.0f), x1 = std::min(c.x, screen.x);
            if (around == 0 && x1 > x0) spans.push_back({x0, x1, static_cast<float>(row) * step});
        }
    }
    return spans;
}

} // namespace

void RenderTabVector(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw) {
    if (gui.currentWorkspaceTab != 9) return;

    ImGui::TextWrapped("On screen, ink is drawn by the graphics chip. For SVG, PDF and the clipboard it becomes "
                       "an outline instead. This tab shows that outline on top of your last stroke.");

    ImGui::SeparatorText("Show on the canvas");
    needsRedraw |= ImGui::Checkbox("Exported ink", &gui.vectorShowFill);
    HelpTooltip("The outline filled in, exactly as an SVG viewer does. It must cover your stroke completely: "
                "any ink that still shows its own colour is missing from the export.");
    ImGui::SameLine();
    needsRedraw |= ImGui::Checkbox("Edge", &gui.vectorShowEdge);
    ImGui::SameLine();
    needsRedraw |= ImGui::Checkbox("Points", &gui.vectorShowPoints);
    HelpTooltip("Every point of the outline. Fewer points make a smaller file.");
    ImGui::Checkbox("Keep strokes", &gui.vectorKeepStrokes);
    HelpTooltip("Off: every new stroke clears the page.");

    ImGui::SeparatorText("Settings");
    auto& engine = layerManager.GetLiveEngine();
    auto config = engine.GetConfig();
    if (ImGui::SliderFloat("Tolerance", &config.vectorExport.toleranceMm, 0.001f, 0.2f, "%.3f mm",
                           ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp)) {
        engine.SetConfig(config);
        needsRedraw = true;
    }
    HelpTooltip("How far the outline may stray from the true edge of the ink. Higher: smaller file, coarser "
                "curves.");
    needsRedraw |= ImGui::Combo("Pen tip", &gui.vectorPenTip, "Round\0Chisel\0Square\0");
    HelpTooltip("Only changes the export of solid pen lines. The ink on screen stays round, so with another tip "
                "the two do not match.");

    ImGui::SeparatorText("Last stroke");
    const DocumentStroke* stroke = LastOutlinedStroke(layerManager);
    if (!stroke) {
        ImGui::TextWrapped("Draw a stroke with any brush except the painting ones.");
        gui.vectorOutline.clear();
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    gui.vectorOutline = Folio::InkEngine::BuildBrushOutline(stroke->points, BrushOf(*stroke), &config,
                                                            static_cast<Folio::CapType>(gui.vectorPenTip));
    const std::chrono::duration<double, std::milli> buildTime = std::chrono::steady_clock::now() - start;

    const auto& verbs = gui.vectorOutline.verbs();
    ImGui::Text("Stroke points:  %zu", stroke->points.size());
    ImGui::Text("Outline points: %zu in %zu loops", gui.vectorOutline.points().size(),
                static_cast<size_t>(std::count(verbs.begin(), verbs.end(), Folio::PathVerb::MoveTo)));
    std::string svg;
    AppendStroke(svg, *stroke, config, gui.vectorPenTip);
    ImGui::Text("SVG size:       %.1f KB", static_cast<double>(svg.size()) / 1024.0);
    ImGui::Text("Build time:     %.3f ms", buildTime.count());

    ImGui::SeparatorText("Export");
    static size_t exportedChars = 0;
    if (ImGui::Button(kExportLabel)) {
        const std::string page = BuildSvg(layerManager, config, gui.vectorPenTip);
#if defined(__ANDROID__)
        // No system clipboard without an SDL window: save it for `adb exec-out run-as <package> cat files/...`
        std::FILE* file = std::fopen("/data/data/org.foliosketch.inspector/files/page.svg", "w");
        exportedChars = file ? std::fwrite(page.data(), 1, page.size(), file) : 0;
        if (file) std::fclose(file);
#else
        ImGui::SetClipboardText(page.c_str());
        exportedChars = page.size();
#endif
    }
    HelpTooltip("Every stroke and fill on the page, in millimetres. Painting-brush strokes and paper grain are left out.");
    if (exportedChars > 0) ImGui::Text(kExportDone, exportedChars);
}

void RenderVectorOverlay(const InspectorGui& gui, const LayerManager& layerManager, int fbWidth, int fbHeight) {
    if (gui.currentWorkspaceTab != 9 || gui.vectorOutline.empty()) return;

    const ImVec2 screen = ImGui::GetIO().DisplaySize;
    if (screen.x <= 0.0f || screen.y <= 0.0f) return;
    const ImVec2 fbScale(static_cast<float>(fbWidth) / screen.x, static_cast<float>(fbHeight) / screen.y);
    const auto loops = ToScreenLoops(gui.vectorOutline, layerManager.GetCanvasState(), fbScale);
    ImDrawList* draw = ImGui::GetBackgroundDrawList();

    if (gui.vectorShowFill) {
        // Coarser strips when there would be too many to draw
        float step = 1.0f;
        auto spans = FillSpans(loops, screen, step);
        while (spans.size() > kMaxFillSpans && step < 16.0f) {
            step *= 2.0f;
            spans = FillSpans(loops, screen, step);
        }
        for (const Span& s : spans) {
            draw->AddRectFilled(ImVec2(s.x0, s.y), ImVec2(s.x1, s.y + step), IM_COL32(0, 200, 140, 255));
        }
    }

    size_t drawn = 0;
    for (const auto& loop : loops) {
        drawn += loop.size();
        if (drawn > kMaxEdgePoints) break;
        if (gui.vectorShowEdge) {
            draw->AddPolyline(loop.data(), static_cast<int>(loop.size()), IM_COL32(255, 80, 200, 255), ImDrawFlags_Closed, 1.0f);
        }
        if (gui.vectorShowPoints) {
            for (const ImVec2& p : loop) {
                draw->AddRectFilled(ImVec2(p.x - 1.5f, p.y - 1.5f), ImVec2(p.x + 1.5f, p.y + 1.5f), IM_COL32(255, 225, 60, 255));
            }
        }
    }
}

} // namespace Folio::V2
