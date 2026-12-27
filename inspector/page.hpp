// The strokes on the page, and undo and redo.
//
// Every change goes between Begin and Commit, and becomes one step for undo however much it
// changes:
//
//   page.Begin();  page.Add(stroke);  page.Commit();

#ifndef FOLIO_INSPECTOR_PAGE_HPP_
#define FOLIO_INSPECTOR_PAGE_HPP_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "folio_sketch.hpp"

namespace Inspector {

// A stroke on the page. It never changes; an edited stroke is a new one.
struct PageStroke {
  Folio::Stroke stroke;
  Folio::BoundingBox2D bounds;  // Of all its ink, mm
  // How many points it had before the clean-up at pen up. 0 if not known, as for an erased piece.
  size_t pointsBefore;
  // What is inside stroke.shape. A filled area without an outline is a stroke without points.
  Folio::InfillStyle fill;
};

class Page {
 private:
  // Undo keeps lists, not copies of the ink: the strokes are shared between them
  using List = std::vector<std::shared_ptr<const PageStroke>>;
  static constexpr size_t kMostSteps = 100;

  List m_strokes;  // In drawing order, the newest on top
  std::vector<List> m_undo;
  std::vector<List> m_redo;

  List m_before;  // As it was at Begin
  uint64_t m_versionBefore = 0;
  uint64_t m_version = 0;     // A new number after every change
  bool m_isChanging = false;  // Between Begin and Commit

 public:
  // One change
  void Begin();
  void Add(Folio::Stroke stroke, size_t pointsBefore = 0, const Folio::InfillStyle& fill = {});
  void AddBelowInk(Folio::Stroke stroke, const Folio::InfillStyle& fill);  // Above other areas
  void Replace(size_t index, std::vector<Folio::Stroke> pieces);           // By none, one or more
  void RemoveAll();
  void Commit();  // Nothing is stored for undo if nothing changed
  void Cancel();  // Puts everything back as it was at Begin

  // Puts another stroke in the place of one. Outside Begin and Commit there is no step for undo:
  // for trying out settings. Returns the new one, or nothing if `old` is not on the page.
  std::shared_ptr<const PageStroke> Swap(const std::shared_ptr<const PageStroke>& old,
                                         Folio::Stroke stroke, size_t pointsBefore,
                                         const Folio::InfillStyle& fill = {});

  void Undo();
  void Redo();
  [[nodiscard]] bool CanUndo() const { return !m_isChanging && !m_undo.empty(); }
  [[nodiscard]] bool CanRedo() const { return !m_isChanging && !m_redo.empty(); }
  [[nodiscard]] bool IsChanging() const { return m_isChanging; }

  [[nodiscard]] const List& GetStrokes() const { return m_strokes; }
  // Another number after every change, to see whether something changed
  [[nodiscard]] uint64_t GetVersion() const { return m_version; }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_PAGE_HPP_
