// Which shape a stroke looks like, and snapping to it by holding still.

#include <imgui.h>

#include "inspector/tabs/tab.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

bool ShowSnapping(Folio::InkingConfig& s) {
  auto& snap = s.shapeSnapping;
  bool changed = Toggle("Hold still to snap", snap.enableHoldToSnap);
  if (!snap.enableHoldToSnap) return changed;
  changed |= Slider("Hold for", snap.holdDwellDurationSec, 0.1f, 2.0f, "%.2f s");
  changed |= Toggle("Resize after the snap", snap.resizeAfterSnap,
                    "On: keep the pen down to resize and turn the shape. Off: it stays as it is.");
  changed |= Slider("Straighten if this close", snap.axisSnapAngleDeg, 0.0f, 20.0f, "%.0f deg",
                    "To 0, 45 or 90 degrees. 0 turns it off.");
  return changed;
}

bool ShowShapeFits(Folio::InkingConfig& s) {
  auto& f = s.shapeSnapping;
  bool changed = false;
  changed |= Slider("Still means within", f.movementThresholdMm, 0.2f, 5.0f, "%.1f mm");
  changed |= Slider("Shortest shape", f.minShapeLengthMm, 0.0f, 30.0f, "%.0f mm");
  changed |= Slider("Ends count as closed within", f.loopClosureGapMm, 1.0f, 40.0f, "%.0f mm");
  ImGui::TextDisabled("Higher accepts sloppier drawings");
  changed |= Slider("Line", f.lineStraightnessRatio, 0.0f, 0.2f, "%.3f");
  changed |= Slider("Circle", f.circleFitToleranceRatio, 0.0f, 0.5f, "%.2f");
  changed |= Slider("Circle or square: unequal sides", f.circleAspectTolerance, 0.0f, 0.5f, "%.2f");
  changed |= Slider("Ellipse", f.ellipseFitToleranceRatio, 0.0f, 0.5f, "%.2f");
  changed |= Slider("Triangle", f.triangleFitToleranceRatio, 0.0f, 0.5f, "%.2f");
  changed |= Slider("Rectangle", f.rectangleFitToleranceRatio, 0.0f, 0.5f, "%.2f");
  changed |= Slider("Square", f.squareFitToleranceRatio, 0.0f, 0.5f, "%.2f");
  changed |= Slider("Other four sides", f.quadFitToleranceRatio, 0.0f, 0.5f, "%.2f");
  changed |= Slider("Pentagon", f.pentagonFitTolerance, 0.0f, 0.5f, "%.2f");
  changed |= Slider("Star", f.starFitTolerance, 0.0f, 0.5f, "%.2f");
  changed |= Slider("Star: perfect if this even", f.starEvennessTolerance, 0.0f, 1.0f, "%.2f",
                    "How far its corners may be from a perfect star, as a share of its radius. A "
                    "more uneven star keeps its own corners. 0 always keeps them, 1 never.");
  changed |= Slider("Heart", f.heartFitTolerance, 0.0f, 0.5f, "%.2f");
  changed |=
      Slider("Right triangle: corner within", f.rightTriangleToleranceDeg, 0.0f, 45.0f, "%.0f deg");
  changed |= Slider("Rectangle: corners within", f.rectAngleToleranceDeg, 0.0f, 45.0f, "%.0f deg");
  changed |=
      Slider("A corner is a bend over", f.polygonCornerAngleThresholdDeg, 10.0f, 90.0f, "%.0f deg");
  return changed;
}

class RecognizerTab : public Tab {
 private:
  Inspected& m_inspected;
  bool m_showShape = true;
  Folio::ShapeRecognitionResult m_result;  // As of this frame

 public:
  explicit RecognizerTab(Inspected& inspected) : m_inspected(inspected) {}

  [[nodiscard]] const char* GetName() const override { return "Recognizer"; }

  void ShowSettings() override {
    TunePen(
        m_inspected.pen,
        [](Folio::InkingConfig& s) {
          bool changed = ShowSnapping(s);
          if (ImGui::CollapsingHeader("What counts as a shape")) changed |= ShowShapeFits(s);
          return changed;
        },
        [](Folio::InkingConfig& s, const Folio::InkingConfig& defaults) {
          s.shapeSnapping = defaults.shapeSnapping;
        });
  }

  void ShowMarkButtons() override { MarkButton("Shape found", kKeptColor, m_showShape); }

  void ShowData() override {
    const Recording& r = m_inspected.recording;
    const Folio::InkingConfig& settings = m_inspected.pen.GetSettings();
    const auto& points = r.isWriting ? r.smoothed : r.kept;
    m_result = {};
    if (points.empty()) return;
    m_result = Folio::InkEngine::RecognizeShape(points, settings);

    double length = 0.0;
    for (size_t i = 1; i < points.size(); ++i) length += Distance(points[i - 1], points[i]);
    const double ends = Distance(points.front(), points.back());

    {
      ValueTable table(11.0f, 14.0f);
      table.Row("Looks like", "%s", Folio::ShapeName(m_result.type));
      table.Row("Sure", "%.0f %%", m_result.confidence * 100.0f);
      if (r.shape.kind != Folio::ShapeKind::None)
        table.Row("Snapped", "%s", "yes");
      else
        table.Row("Hold", "%.0f %%", r.holdProgress * 100.0f);
    }
    ValueTable table(13.0f, 28.0f);
    table.Row("Length", "%.1f mm", length);
    table.Row("Start to end", "%.1f mm", ends);
    // How much longer than the straight way. This is how the recognizer tells a line from the rest.
    const double extra = ends > 0.1 ? (length / ends - 1.0) * 100.0 : 1e9;
    const float most = settings.shapeSnapping.lineStraightnessRatio * 100.0f;
    if (extra > 100.0)
      table.Row("Detour", "%s", "too long for a line");
    else
      table.Row("Detour", "%.1f %% (a line: under %.1f)", extra, most);
  }

  void DrawMarks(Screen& screen) override {
    if (m_showShape) DrawLines(screen, m_result.syntheticPoints, kKeptColor);
  }
};

}  // namespace

std::unique_ptr<Tab> MakeRecognizerTab(Inspected& inspected) {
  return std::make_unique<RecognizerTab>(inspected);
}

}  // namespace Inspector
