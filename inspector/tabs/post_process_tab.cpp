// The clean-up when the pen lifts: smoother width, thin end, fewer points.

#include <imgui.h>

#include "inspector/tabs/speed_test.hpp"
#include "inspector/tabs/tab.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

bool ShowPenUp(Folio::InkingConfig& s) {
  auto& d = s.dynamics;
  auto& post = s.postProcessing;
  bool changed = Toggle("Smooth the width", d.enableGaussianRadiusSmoothing);
  changed |=
      Slider("Smooth the width over", d.radiusSmoothingKernelSigmaMm, 0.1f, 10.0f, "%.1f mm");
  changed |= Slider("How often", d.radiusSmoothingPasses, 1, 10);
  changed |= Slider("Thin the end over", d.tailTaperLengthMm, 0.0f, 30.0f, "%.1f mm");
  changed |= Slider("Shape of the end", d.tailTaperPower, 0.2f, 5.0f, "%.1f");
  changed |= Toggle("Drop unneeded points", post.enableSimplification,
                    "Makes stored strokes 3 to 4 times smaller.");
  changed |=
      Slider("Points: line may move", post.simplificationToleranceMm, 0.001f, 0.5f, "%.3f mm");
  changed |=
      Slider("Points: keep bends over", post.simplificationMaxTurnDeg, 0.5f, 30.0f, "%.1f deg");
  changed |= Slider("Points: keep width changes over", post.simplificationRadiusTolerance, 0.01f,
                    0.5f, "%.2f");
  changed |= Toggle("Smooth curves", post.enableCurveSmoothing,
                    "Joins the points with a curve instead of straight pieces, so that round parts "
                    "stay round with few points. Shows on the whole page.");
  changed |= Slider("Curves: turn per piece", post.curveSmoothingMaxTurnDeg, 0.5f, 15.0f,
                    "%.1f deg", "Less is rounder, with more pieces to draw.");
  changed |= Toggle("Keep the line before clean-up", post.keepRawPoints);
  return changed;
}

// How much memory strokes take, and would take with all their points
struct Saving {
  size_t strokes = 0;
  size_t bytesBefore = 0;
  size_t bytes = 0;

  void Add(const PageStroke& item) {
    if (item.pointsBefore == 0) return;
    ++strokes;
    bytesBefore += sizeof(Folio::Stroke) + item.pointsBefore * sizeof(Folio::StrokePoint);
    bytes += GetMemoryUse(item.stroke);
  }

  void ShowRows(ValueTable& table) const {
    const double before = static_cast<double>(bytesBefore) / 1000.0;
    const double after = static_cast<double>(bytes) / 1000.0;
    table.Row("Memory", "%.1f -> %.1f KB", before, after);
    if (bytesBefore == 0) return;
    // Below zero if the line before clean-up is kept too
    table.Row("Saved", "%.1f KB (%.0f%%)", before - after, (before - after) / before * 100.0);
  }
};

class PostProcessTab : public Tab {
 private:
  Inspected& m_inspected;
  bool m_showBefore = false;
  bool m_showKept = true;

 public:
  explicit PostProcessTab(Inspected& inspected) : m_inspected(inspected) {}

  [[nodiscard]] const char* GetName() const override { return "Post-process"; }
  [[nodiscard]] Step GetLastStep() const override { return Step::CleanUp; }

  void ShowSettings() override {
    TunePen(m_inspected.pen, ShowPenUp,
            [](Folio::InkingConfig& s, const Folio::InkingConfig& defaults) {
              s.postProcessing = defaults.postProcessing;
              CopyPenUpWidth(defaults, s);
            });
  }

  void ShowMarkButtons() override {
    MarkButton("Points before", kSmoothedColor, m_showBefore);
    MarkButton("Points kept", kKeptColor, m_showKept);
  }

  void ShowData() override {
    const Recording& r = m_inspected.recording;
    {
      ValueTable table(9.0f, 17.0f);
      if (r.isWriting) {
        table.Row("Points", "%zu", r.smoothed.size());
      } else {
        table.Row("Points", "%zu -> %zu", r.smoothed.size(), r.kept.size());
        if (const auto item = r.onPage.lock()) {
          Saving saving;
          saving.Add(*item);
          saving.ShowRows(table);
        }
        table.Row("Pen up", "%.3f ms", r.penUpMs);
      }
      table.Row("Length", "%.1f mm", GetLengthMm(r));
    }
    {
      Saving saving;
      for (const auto& item : m_inspected.page.GetStrokes()) saving.Add(*item);
      ValueTable table(9.0f, 19.0f);
      table.Row("Page", "%zu strokes", saving.strokes);
      saving.ShowRows(table);
    }
    ShowGraphs(m_inspected, {MakeWidthGraph(m_inspected)});
  }

  void DrawMarks(Screen& screen) override {
    const Recording& r = m_inspected.recording;
    if (m_showBefore) DrawDots(screen, r.smoothed, 1.5f, kSmoothedColor);
    if (m_showKept) DrawDots(screen, r.kept, 2.5f, kKeptColor);
  }
};

}  // namespace

std::unique_ptr<Tab> MakePostProcessTab(Inspected& inspected) {
  return std::make_unique<PostProcessTab>(inspected);
}

}  // namespace Inspector
