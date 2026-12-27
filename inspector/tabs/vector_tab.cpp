// The finished stroke as outlines, the way it goes into an SVG or a PDF.

#include <imgui.h>

#include <cstdio>
#include <string>

#include "inspector/stopwatch.hpp"
#include "inspector/tabs/tab.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

std::string MakeSvg(const Folio::Stroke& stroke, const std::vector<Folio::OutlineLayer>& layers) {
  const Folio::BoundingBox2D box = Folio::GetBounds(stroke);
  char text[256];
  std::snprintf(text, sizeof(text),
                "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%.2fmm\" height=\"%.2fmm\" "
                "viewBox=\"%.2f %.2f %.2f %.2f\">\n",
                box.width(), box.height(), box.x0, box.y0, box.width(), box.height());
  std::string svg = text;
  std::snprintf(text, sizeof(text), "<g opacity=\"%.3f\">\n", stroke.brush.opacity);
  svg += text;
  for (const Folio::OutlineLayer& layer : layers) {
    std::snprintf(text, sizeof(text), "<g opacity=\"%.3f\">\n", layer.opacity);
    svg += text;
    for (const Folio::OutlinePart& part : layer.parts) {
      std::snprintf(text, sizeof(text), "<path fill=\"#%02x%02x%02x\" d=\"", part.color.r,
                    part.color.g, part.color.b);
      svg += text + part.path.toSvgPath() + "\"/>\n";
    }
    svg += "</g>\n";
  }
  return svg + "</g>\n</svg>\n";
}

// The outline, with curves as a few straight lines
void DrawPath(Screen& screen, const Folio::InkPath& path, Folio::ColorRgba color) {
  Folio::Point2D start, at;
  const Folio::PathPoint* next = path.points().data();
  const auto drawTo = [&](Folio::Point2D to) {
    screen.DrawLine(at, to, color);
    at = to;
  };
  for (const Folio::PathVerb verb : path.verbs()) {
    switch (verb) {
      case Folio::PathVerb::MoveTo:
        start = at = {next->x, next->y};
        ++next;
        break;
      case Folio::PathVerb::LineTo:
        drawTo({next->x, next->y});
        ++next;
        break;
      case Folio::PathVerb::CubicTo: {
        const Folio::Point2D from = at;
        constexpr int kSteps = 8;
        for (int i = 1; i <= kSteps; ++i) {
          const double t = static_cast<double>(i) / kSteps, u = 1.0 - t;
          const double a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
          drawTo({a * from.x + b * next[0].x + c * next[1].x + d * next[2].x,
                  a * from.y + b * next[0].y + c * next[1].y + d * next[2].y});
        }
        next += 3;
        break;
      }
      case Folio::PathVerb::Close:
        drawTo(start);
        break;
    }
  }
}

class VectorTab : public Tab {
 private:
  Inspected& m_inspected;
  bool m_showOutline = true;
  bool m_showPoints = false;

  // Of the stroke on the page. Made again when that or the setting changes.
  const PageStroke* m_madeFrom = nullptr;
  float m_madeWith = 0.0f;
  std::vector<Folio::OutlineLayer> m_layers;
  std::string m_svg;
  double m_makeMs = 0.0;

  void Make(const PageStroke* stroke) {
    const Folio::InkingConfig& settings = m_inspected.pen.GetSettings();
    if (!stroke) return;
    if (stroke == m_madeFrom && settings.vectorExport.toleranceMm == m_madeWith) return;
    const Stopwatch watch;
    m_layers = Folio::DrawVector(stroke->stroke, settings);
    m_makeMs = watch.GetMs();
    m_svg = MakeSvg(stroke->stroke, m_layers);
    m_madeFrom = stroke;
    m_madeWith = settings.vectorExport.toleranceMm;
  }

 public:
  explicit VectorTab(Inspected& inspected) : m_inspected(inspected) {}

  [[nodiscard]] const char* GetName() const override { return "Vector"; }

  void ShowSettings() override {
    TunePen(
        m_inspected.pen,
        [](Folio::InkingConfig& s) {
          return Slider("Edge may move", s.vectorExport.toleranceMm, 0.001f, 0.2f, "%.3f mm",
                        "Higher gives fewer points and a smaller file.");
        },
        [](Folio::InkingConfig& s, const Folio::InkingConfig& defaults) {
          s.vectorExport = defaults.vectorExport;
        });
    ImGui::BeginDisabled(m_svg.empty());
    if (ImGui::Button("Copy SVG", ImVec2(-1.0f, 0.0f))) ImGui::SetClipboardText(m_svg.c_str());
    ImGui::EndDisabled();
  }

  void ShowMarkButtons() override {
    MarkButton("Outline", kKeptColor, m_showOutline);
    MarkButton("Its points", kSampleColor, m_showPoints);
  }

  void ShowData() override {
    const Recording& r = m_inspected.recording;
    if (r.isWriting) {
      ImGui::TextDisabled("The outline is made when the pen lifts.");
      return;
    }
    Make(r.onPage.lock().get());
    size_t paths = 0, points = 0;
    for (const Folio::OutlineLayer& layer : m_layers) {
      paths += layer.parts.size();
      for (const Folio::OutlinePart& part : layer.parts) points += part.path.points().size();
    }
    ValueTable table(14.0f, 10.0f);
    table.Row("Layers", "%zu", m_layers.size());
    table.Row("Outlines", "%zu", paths);
    table.Row("Points", "%zu", points);
    table.Row("SVG file", "%.1f KB", static_cast<double>(m_svg.size()) / 1000.0);
    table.Row("Time to make", "%.2f ms", m_makeMs);
  }

  void DrawMarks(Screen& screen) override {
    if (m_inspected.recording.isWriting) return;
    for (const Folio::OutlineLayer& layer : m_layers) {
      for (const Folio::OutlinePart& part : layer.parts) {
        if (m_showOutline) DrawPath(screen, part.path, kKeptColor);
        if (!m_showPoints) continue;
        for (const Folio::PathPoint& p : part.path.points()) {
          screen.DrawDot({p.x, p.y}, 2.0f, kSampleColor);
        }
      }
    }
  }
};

}  // namespace

std::unique_ptr<Tab> MakeVectorTab(Inspected& inspected) {
  return std::make_unique<VectorTab>(inspected);
}

}  // namespace Inspector
