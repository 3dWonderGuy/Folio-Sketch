// Erasing whole strokes, or only the part under the eraser.

#ifndef FOLIO_INSPECTOR_ERASER_TOOL_HPP_
#define FOLIO_INSPECTOR_ERASER_TOOL_HPP_

#include "folio_sketch.hpp"
#include "inspector/page.hpp"
#include "inspector/tools/tool.hpp"

namespace Inspector {

class EraserTool : public Tool {
 private:
  Page& m_page;
  float m_radiusMm = 3.0f;
  bool m_wholeStrokes = false;
  bool m_isDown = false;
  Folio::Point2D m_last;  // Where it was at the last sample

  // Erases everything between two places
  void EraseAlong(Folio::Point2D from, Folio::Point2D to);

 public:
  explicit EraserTool(Page& page) : m_page(page) {}

  [[nodiscard]] const char* GetName() const override { return "Eraser"; }
  void Down(const Folio::StylusInputPoint& sample, double zoom) override;
  void Move(const Folio::StylusInputPoint& sample) override;
  void Up() override;
  void Cancel() override;
  void Draw(Screen& screen, Folio::Point2D pointer, double nowSec) override;
  void ShowSettings();
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_ERASER_TOOL_HPP_
