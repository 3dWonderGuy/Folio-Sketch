#include "inspector/page.hpp"

#include <algorithm>
#include <utility>

namespace Inspector {
namespace {

std::shared_ptr<const PageStroke> MakePageStroke(Folio::Stroke stroke, size_t pointsBefore,
                                                 const Folio::InfillStyle& fill) {
  auto made = std::make_shared<PageStroke>();
  made->pointsBefore = pointsBefore;
  made->fill = fill;
  if (stroke.points.empty()) {
    Folio::Point2D least, most;
    Folio::ShapeBounds(stroke.shape, least, most);
    made->bounds.x0 = least.x;
    made->bounds.y0 = least.y;
    made->bounds.x1 = most.x;
    made->bounds.y1 = most.y;
  } else {
    made->bounds = Folio::GetBounds(stroke);
  }
  made->stroke = std::move(stroke);
  return made;
}

}  // namespace

void Page::Begin() {
  m_before = m_strokes;
  m_versionBefore = m_version;
  m_isChanging = true;
}

void Page::Add(Folio::Stroke stroke, size_t pointsBefore, const Folio::InfillStyle& fill) {
  m_strokes.push_back(MakePageStroke(std::move(stroke), pointsBefore, fill));
  ++m_version;
}

void Page::AddBelowInk(Folio::Stroke stroke, const Folio::InfillStyle& fill) {
  const auto ink = std::find_if(m_strokes.begin(), m_strokes.end(),
                                [](const auto& item) { return !item->stroke.points.empty(); });
  m_strokes.insert(ink, MakePageStroke(std::move(stroke), 0, fill));
  ++m_version;
}

void Page::Replace(size_t index, std::vector<Folio::Stroke> pieces) {
  const auto place = m_strokes.erase(m_strokes.begin() + static_cast<std::ptrdiff_t>(index));
  List made;
  for (Folio::Stroke& piece : pieces) made.push_back(MakePageStroke(std::move(piece), 0, {}));
  m_strokes.insert(place, made.begin(), made.end());
  ++m_version;
}

void Page::RemoveAll() {
  if (m_strokes.empty()) return;
  m_strokes.clear();
  ++m_version;
}

void Page::Commit() {
  m_isChanging = false;
  if (m_version == m_versionBefore) return;
  m_undo.push_back(std::move(m_before));
  if (m_undo.size() > kMostSteps) m_undo.erase(m_undo.begin());
  m_redo.clear();
  m_versionBefore = m_version;
}

void Page::Cancel() {
  if (!m_isChanging) return;
  m_isChanging = false;
  if (m_version == m_versionBefore) return;
  m_strokes = std::move(m_before);
  m_versionBefore = ++m_version;
}

std::shared_ptr<const PageStroke> Page::Swap(const std::shared_ptr<const PageStroke>& old,
                                             Folio::Stroke stroke, size_t pointsBefore,
                                             const Folio::InfillStyle& fill) {
  // Nearly always the last one
  const auto found = std::find(m_strokes.rbegin(), m_strokes.rend(), old);
  if (found == m_strokes.rend()) return nullptr;
  *found = MakePageStroke(std::move(stroke), pointsBefore, fill);
  ++m_version;
  return *found;
}

void Page::Undo() {
  if (!CanUndo()) return;
  m_redo.push_back(std::move(m_strokes));
  m_strokes = std::move(m_undo.back());
  m_undo.pop_back();
  ++m_version;
}

void Page::Redo() {
  if (!CanRedo()) return;
  m_undo.push_back(std::move(m_strokes));
  m_strokes = std::move(m_redo.back());
  m_redo.pop_back();
  ++m_version;
}

}  // namespace Inspector
