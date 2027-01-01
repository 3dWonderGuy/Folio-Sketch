// How ink is put on the screen: its edge, and lines thinner than a pixel. These are settings of the
// renderer in folio_backends, not of the pen, so they change nothing in the stroke itself.

#include <imgui.h>

#include <algorithm>

#include "inspector/tabs/tab.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

using Folio::Backends::EdgeStyle;

class RenderingTab : public Tab {
 private:
  Inspected& m_inspected;

  // One place of the line: how wide it is, and how it is shown
  void ShowPlace(ValueTable& table, const char* name, float widthMm) const {
    const EdgeStyle& edge = m_inspected.screen.GetEdgeStyle();
    const float widthPx = widthMm * static_cast<float>(m_inspected.screen.GetView().Scale());
    const float shownPx = std::max(widthPx, edge.thinnestPx);
    const float strength = shownPx > widthPx ? std::max(widthPx / shownPx, edge.palest) : 1.0f;
    table.Row(name, "%.2f mm = %.2f px, drawn as %.2f px at %.0f %%", widthMm, widthPx, shownPx,
              strength * 100.0f);
  }

 public:
  explicit RenderingTab(Inspected& inspected) : m_inspected(inspected) {}

  [[nodiscard]] const char* GetName() const override { return "Rendering"; }

  void ShowSettings() override {
    EdgeStyle edge = m_inspected.screen.GetEdgeStyle();
    const bool isReset = ImGui::Button("Reset this tab", ImVec2(-1.0f, 0.0f));
    bool changed = isReset;
    if (isReset) edge = {};
    ImGui::TextDisabled("For all ink, also while writing");

    ImGui::SeparatorText("Edge");
    changed |= Slider("Soft edge", edge.softEdgePx, 0.5f, 4.0f, "%.1f px",
                      "How wide the edge fades. Less is sharper, but slanted lines get stair "
                      "steps.\n\nEdgeStyle::softEdgePx");

    ImGui::SeparatorText("Zoomed out");
    changed |= Slider("Thinnest line", edge.thinnestPx, 0.0f, 3.0f, "%.1f px",
                      "Ink is never drawn thinner than this. More is bolder and blurrier. 0 always "
                      "draws the true width, and thin lines break up.\n\nEdgeStyle::thinnestPx");
    changed |= Slider("Palest", edge.palest, 0.0f, 1.0f, "%.2f",
                      "A line that is too thin gets paler, down to this. 0 lets it fade away "
                      "completely, 1 keeps it at full strength.\n\nEdgeStyle::palest");
    if (changed) m_inspected.screen.SetEdgeStyle(edge);

    float errorPx = static_cast<float>(m_inspected.screen.GetDetailError());
    if (isReset) errorPx = static_cast<float>(Folio::DrawDetail{}.maxErrorPx);
    const bool isMoved = Slider("Detail error", errorPx, 0.0f, 10.0f, "%.2f px",
                                "Below 100 % zoom, finished plain strokes leave out points that "
                                "nobody can see. This is how far the line may be off. More is "
                                "faster, but curves get corners. 0 draws every detail.\n\n"
                                "DrawDetail::maxErrorPx");
    if (isMoved || isReset) m_inspected.screen.SetDetailError(errorPx);
  }

  void ShowData() override {
    const Recording& r = m_inspected.recording;
    const auto& points = r.isWriting ? r.smoothed : r.kept;
    if (points.empty()) return;
    const auto [thin, thick] = std::minmax_element(
        points.begin(), points.end(), [](const auto& a, const auto& b) { return a.r < b.r; });
    const View& view = m_inspected.screen.GetView();
    ValueTable table(10.0f, 48.0f);
    table.Row("Zoom", "%.0f %%, %.1f px to the mm", view.zoom * 100.0, view.Scale());
    ShowPlace(table, "Thinnest", 2.0f * thin->r);
    ShowPlace(table, "Thickest", 2.0f * thick->r);
  }
};

}  // namespace

std::unique_ptr<Tab> MakeRenderingTab(Inspected& inspected) {
  return std::make_unique<RenderingTab>(inspected);
}

}  // namespace Inspector
