// Shapes drawn from a menu, and everything that can be inside them.

#include <imgui.h>

#include <memory>

#include "inspector/stopwatch.hpp"
#include "inspector/tabs/tab.hpp"
#include "inspector/tools/bucket_tool.hpp"
#include "inspector/tools/shape_tool.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

constexpr const char* kFillNames[] = {
    "None",
    "Solid",
    "Lines, diagonal",
    "Lines, crossed",
    "Lines, horizontal",
    "Lines, vertical",
    "Dots",
    "Gradient, straight",
    "Gradient, round",
};

// A color and how much of it is seen
bool ShowColor(const char* label, const char* opacityLabel, Folio::ColorRgba& color) {
  Label(label);
  bool changed = ColorPicker(label, color);
  float opacity = static_cast<float>(color.a) / 255.0f;
  if (Slider(opacityLabel, opacity, 0.0f, 1.0f, "%.2f")) changed = true;
  // Also after a new color, because the ready ones are opaque
  color.a = static_cast<uint8_t>(opacity * 255.0f + 0.5f);
  return changed;
}

bool ShowFill(Folio::InfillStyle& fill) {
  using enum Folio::InfillType;
  bool changed = Choice("Fill", fill.type, kFillNames);
  if (fill.type == None) return changed;

  const bool isGradient = fill.type == LinearGradient || fill.type == RadialGradient;
  const bool isHatch = fill.type >= HatchDiagonal && fill.type <= HatchDots;
  changed |=
      ShowColor(isGradient ? "Color at the start" : "Fill color", "Fill opacity", fill.color);
  if (isGradient) changed |= ShowColor("Color at the end", "Opacity at the end", fill.color2);

  const auto slider = [&](const char* label, double& value, float least, float most,
                          const char* format, const char* help) {
    float shown = static_cast<float>(value);
    if (!Slider(label, shown, least, most, format, help)) return;
    value = shown;
    changed = true;
  };
  if (isHatch) {
    slider("Distance", fill.spacingMm, 0.0f, 15.0f, "%.1f mm", "Between lines. 0 is automatic.");
    slider("Thickness", fill.lineWidthMm, 0.0f, 3.0f, "%.2f mm",
           "Of the lines, or the radius of the dots. 0 is automatic: it follows the outline.");
  }
  if (isHatch || fill.type == LinearGradient) {
    slider("Direction", fill.angleDeg, -90.0f, 90.0f, "%.0f deg", nullptr);
  }
  changed |= Toggle("Leave crossed parts empty", fill.evenOdd,
                    "Where an outline crosses itself, as in the middle of a five-pointed star "
                    "drawn in one go.");
  return changed;
}

class ShapesTab : public Tab {
 private:
  enum class Use { Shape, Bucket, Pen };

  Inspected& m_inspected;
  Folio::InfillStyle m_fill;
  ShapeTool m_shape{m_inspected.page, m_inspected.pen.GetBrush(), m_fill};
  BucketTool m_bucket{m_inspected.page, m_fill};
  Use m_use = Use::Shape;
  bool m_redrawLast = true;
  bool m_showEdge = false;
  bool m_showTriangles = false;

  // Of the last fill. Made again when that changes.
  const PageStroke* m_measured = nullptr;
  Folio::FillGeometry m_geometry;
  double m_fillMs = 0.0;

  // What was drawn or filled last
  [[nodiscard]] std::shared_ptr<const PageStroke> GetLast() const {
    return m_use == Use::Bucket ? m_bucket.GetLast() : m_shape.GetLast();
  }

  void Measure(const PageStroke* item) {
    if (item == m_measured) return;
    m_measured = item;
    m_geometry.Clear();
    m_fillMs = 0.0;
    if (!item) return;
    const Stopwatch watch;
    m_geometry = Folio::Fill(item->stroke.shape, item->fill);
    m_fillMs = watch.GetMs();
  }

  bool ShowOutline() {
    if (!ImGui::CollapsingHeader("Pen: color and width")) return false;
    Folio::Brush& brush = m_inspected.pen.EditBrush();
    Label("Color");
    bool changed = ColorPicker("outline", brush.color);
    changed |= Slider("Width", brush.widthMm, 0.1f, 20.0f, "%.1f mm", nullptr,
                      ImGuiSliderFlags_Logarithmic);
    changed |= Choice("Line pattern", brush.pattern, {"Solid", "Dashed", "Dotted", "Dash dot"});
    ImGui::TextDisabled("Brush: %s", brush.name.c_str());
    return changed;
  }

 public:
  explicit ShapesTab(Inspected& inspected) : m_inspected(inspected) {
    m_fill.type = Folio::InfillType::Solid;
    m_fill.color = {0, 115, 255, 160};
    m_fill.color2 = {230, 60, 60, 160};
  }

  [[nodiscard]] const char* GetName() const override { return "Shapes"; }

  // Without the recognizer
  [[nodiscard]] Step GetLastStep() const override { return Step::CleanUp; }
  [[nodiscard]] bool NeedsRecording() const override { return false; }

  [[nodiscard]] Tool* GetTool() override {
    if (m_use == Use::Shape) return &m_shape;
    if (m_use == Use::Bucket) return &m_bucket;
    return nullptr;
  }

  void ShowSettings() override {
    Choice("The pen", m_use, {"Draws a shape", "Fills: paint bucket", "Writes"});
    Toggle("Try changes on last one", m_redrawLast,
           "Changing a setting makes the last shape or fill again.");
    ImGui::Separator();
    bool changed = false;
    if (m_use == Use::Shape) changed |= m_shape.ShowSettings();
    if (m_use == Use::Bucket) m_bucket.ShowSettings();
    if (m_use != Use::Bucket) changed |= ShowOutline();
    if (m_use != Use::Pen) {
      ImGui::SeparatorText("Fill");
      changed |= ShowFill(m_fill);
    }
    if (!changed || !m_redrawLast) return;
    if (m_use == Use::Shape) m_shape.Redraw();
    if (m_use == Use::Bucket) m_bucket.Redraw();
  }

  void ShowMarkButtons() override {
    MarkButton("Edge", kKeptColor, m_showEdge);
    MarkButton("Triangles", kSmoothedColor, m_showTriangles);
  }

  void ShowData() override {
    const auto last = GetLast();
    Measure(last.get());
    if (m_use == Use::Bucket) {
      const Folio::FillRegion& area = m_bucket.GetArea();
      ImGui::TextUnformatted(m_bucket.GetResult());
      ValueTable table(14.0f, 12.0f);
      table.Row("Area", "%.0f mm2", area.areaMm2);
      table.Row("Border strokes", "%zu", area.sources.size());
      table.Row("Islands", "%zu", area.holes.size());
      table.Row("Finding it", "%.2f ms", m_bucket.GetFindMs());
    }
    if (!last) {
      if (m_use != Use::Bucket) ImGui::TextDisabled("Drag on the page to draw a shape.");
      return;
    }
    const Folio::ShapeDefinition& shape = last->stroke.shape;
    if (m_use != Use::Bucket) {
      ValueTable table(14.0f, 14.0f);
      if (shape.kind != Folio::ShapeKind::None) {
        table.Row("Size", "%.1f x %.1f mm", shape.width, shape.height);
        table.Row("Turned by", "%.0f deg", shape.rotationRad * kToDegrees);
      }
      table.Row("Outline points", "%zu", last->stroke.points.size());
    }
    if (!shape.IsClosed()) return;
    ValueTable table(16.0f, 10.0f);
    table.Row("Making the fill", "%.3f ms", m_fillMs);
    table.Row("Triangles", "%zu", m_geometry.mesh.indices.size() / 3);
    table.Row("Lines and dots", "%zu", m_geometry.lines.size());
  }

  void DrawMarks(Screen& screen) override {
    const auto last = GetLast();
    if (!last) return;
    if (m_showTriangles) {
      const auto& mesh = m_geometry.mesh;
      const auto place = [&](size_t i) {
        const Folio::FillVertex& v = mesh.vertices[mesh.indices[i]];
        return Folio::Point2D{v.x, v.y};
      };
      for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        screen.DrawLine(place(i), place(i + 1), kSmoothedColor);
        screen.DrawLine(place(i + 1), place(i + 2), kSmoothedColor);
        screen.DrawLine(place(i + 2), place(i), kSmoothedColor);
      }
    }
    if (m_showEdge && last->stroke.shape.IsClosed()) {
      const auto draw = [&](const std::vector<Folio::Point2D>& edge) {
        for (size_t i = 0; i < edge.size(); ++i) {
          screen.DrawLine(edge[i], edge[(i + 1) % edge.size()], kKeptColor);
        }
      };
      draw(Folio::BuildOutline(last->stroke.shape));
      for (const auto& hole : Folio::BuildHoles(last->stroke.shape)) draw(hole);
    }
  }
};

}  // namespace

std::unique_ptr<Tab> MakeShapesTab(Inspected& inspected) {
  return std::make_unique<ShapesTab>(inspected);
}

}  // namespace Inspector
