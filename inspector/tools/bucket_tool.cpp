#include "inspector/tools/bucket_tool.hpp"

#include <imgui.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "inspector/stopwatch.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

bool Contains(const PageStroke& item, Folio::Point2D place) {
  const auto rule = item.fill.evenOdd ? Folio::FillRule::EvenOdd : Folio::FillRule::NonZero;
  if (!Folio::PointInFill(Folio::BuildOutline(item.stroke.shape), place, rule)) return false;
  const auto holes = Folio::BuildHoles(item.stroke.shape);
  return std::none_of(holes.begin(), holes.end(),
                      [&](const auto& hole) { return Folio::PointInFill(hole, place); });
}

const char* Explain(Folio::RegionStatus status) {
  switch (status) {
    case Folio::RegionStatus::Ok:
      return "Filled";
    case Folio::RegionStatus::Unbounded:
      return "Not filled: the area is open";
    case Folio::RegionStatus::TooBig:
      return "Not filled: larger than the limit";
    case Folio::RegionStatus::TooSmall:
      return "Not filled: smaller than the limit";
    case Folio::RegionStatus::OnInk:
      return "Not filled: on a line, or too narrow";
  }
  return "";
}

// The library has these in double
bool Slider(const char* label, double& value, float least, float most, const char* format,
            const char* help = nullptr) {
  float shown = static_cast<float>(value);
  if (!Inspector::Slider(label, shown, least, most, format, help)) return false;
  value = shown;
  return true;
}

}  // namespace

void BucketTool::FillAt(Folio::Point2D place) {
  if (m_fill.type == Folio::InfillType::None) {
    m_result = "Choose a fill first";
    return;
  }
  if (ChangeFillAt(place)) return;

  std::vector<const Folio::Stroke*> strokes;
  for (const auto& item : m_page.GetStrokes()) {
    if (!item->stroke.points.empty()) strokes.push_back(&item->stroke);
  }
  const Stopwatch watch;
  m_area = Folio::FindArea(strokes, place, m_settings);
  m_findMs = watch.GetMs();
  m_result = Explain(m_area.status);
  if (m_area.status != Folio::RegionStatus::Ok) return;

  Folio::Stroke area;  // Without points, so without an outline
  area.shape = Folio::ShapeFromRegion(m_area);
  m_page.Begin();
  m_page.AddBelowInk(std::move(area), m_fill);
  m_page.Commit();
  // It is the last of the areas below the ink
  const auto& all = m_page.GetStrokes();
  const auto ink = std::find_if(all.begin(), all.end(),
                                [](const auto& item) { return !item->stroke.points.empty(); });
  m_onPage = *(ink - 1);
}

bool BucketTool::ChangeFillAt(Folio::Point2D place) {
  const auto& all = m_page.GetStrokes();
  for (size_t i = all.size(); i-- > 0;) {  // The one on top first
    const auto item = all[i];
    if (item->fill.type == Folio::InfillType::None || !Contains(*item, place)) continue;

    Folio::InfillStyle fill = m_fill;
    fill.outlineWidthMm = item->fill.outlineWidthMm;
    const bool isSame = item->fill == fill;
    m_page.Begin();
    if (isSame && item->stroke.points.empty())
      m_page.Replace(i, {});
    else
      m_onPage = m_page.Swap(item, item->stroke, 0, isSame ? Folio::InfillStyle{} : fill);
    m_page.Commit();
    m_result = isSame ? "Fill taken away" : "Fill changed";
    return true;
  }
  return false;
}

void BucketTool::Redraw() {
  const auto onPage = m_onPage.lock();
  if (!onPage || m_fill.type == Folio::InfillType::None) return;
  if (auto redrawn = m_page.Swap(onPage, onPage->stroke, 0, m_fill)) m_onPage = redrawn;
}

void BucketTool::Draw(Screen& screen, Folio::Point2D pointer, double) {
  screen.DrawCross(pointer, 8.0f, {140, 142, 150, 255});
}

void BucketTool::ShowSettings() {
  ImGui::TextDisabled("Tap inside a closed area. The same\nfill again takes it away.");
  Slider("Bridge gaps up to", m_settings.gapMm, 0.0f, 10.0f, "%.1f mm",
         "Openings in the border up to this width do not let the paint out.");
  Slider("Reach under the ink", m_settings.overlapMm, 0.0f, 2.0f, "%.2f mm",
         "So that no paper shows between the fill and the line.");
  Slider("Largest area", m_settings.maxAreaMm2, 100.0f, 100000.0f, "%.0f mm2");
  Slider("Smallest area", m_settings.minAreaMm2, 0.0f, 100.0f, "%.0f mm2");
  Slider("Smallest island left empty", m_settings.minHoleMm2, 0.0f, 500.0f, "%.0f mm2",
         "Closed shapes inside the area that are smaller than this are painted over.");
  Slider("Grid step", m_settings.cellMm, 0.05f, 1.0f, "%.2f mm",
         "Smaller follows the border more closely, and takes longer.");
}

}  // namespace Inspector
