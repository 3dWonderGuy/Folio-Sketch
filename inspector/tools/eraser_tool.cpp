#include "inspector/tools/eraser_tool.hpp"

#include <imgui.h>

#include <algorithm>

#include "inspector/widgets.hpp"

namespace Inspector {

void EraserTool::Down(const Folio::StylusInputPoint& sample, double) {
  m_page.Begin();
  m_isDown = true;
  m_last = sample;
  EraseAlong(sample, sample);
}

void EraserTool::Move(const Folio::StylusInputPoint& sample) {
  EraseAlong(m_last, sample);
  m_last = sample;
}

void EraserTool::Up() {
  m_isDown = false;
  m_page.Commit();
}

void EraserTool::Cancel() {
  if (!m_isDown) return;
  m_isDown = false;
  m_page.Cancel();
}

void EraserTool::EraseAlong(Folio::Point2D from, Folio::Point2D to) {
  const double left = std::min(from.x, to.x) - m_radiusMm;
  const double right = std::max(from.x, to.x) + m_radiusMm;
  const double top = std::min(from.y, to.y) - m_radiusMm;
  const double bottom = std::max(from.y, to.y) + m_radiusMm;

  // Backwards, because a stroke may become several and move the ones after it
  for (size_t i = m_page.GetStrokes().size(); i-- > 0;) {
    const PageStroke& item = *m_page.GetStrokes()[i];
    const Folio::BoundingBox2D& box = item.bounds;
    if (box.x1 < left || box.x0 > right || box.y1 < top || box.y0 > bottom) continue;
    if (!Folio::Touches(item.stroke, from, to, m_radiusMm)) continue;
    if (m_wholeStrokes)
      m_page.Replace(i, {});
    else
      m_page.Replace(i, Folio::Erase(item.stroke, from, to, m_radiusMm));
  }
}

void EraserTool::Draw(Screen& screen, Folio::Point2D pointer, double) {
  screen.DrawRing(m_isDown ? m_last : pointer, m_radiusMm, {140, 142, 150, 255});
}

void EraserTool::ShowSettings() {
  Slider("Size", m_radiusMm, 0.5f, 20.0f, "%.1f mm", "From the middle to the edge.");
  Toggle("Erase whole strokes", m_wholeStrokes);
}

}  // namespace Inspector
