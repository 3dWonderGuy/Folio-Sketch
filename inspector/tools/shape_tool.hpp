// Draws a shape by dragging, without the recognizer: Folio::MakeStroke makes the outline and
// Folio::Fill the inside. The waves show how an app makes lines of its own.

#ifndef FOLIO_INSPECTOR_SHAPE_TOOL_HPP_
#define FOLIO_INSPECTOR_SHAPE_TOOL_HPP_

#include <memory>

#include "folio_sketch.hpp"
#include "inspector/page.hpp"
#include "inspector/tools/tool.hpp"

namespace Inspector {

class ShapeTool : public Tool {
 private:
  enum class Wave { None, Sine, Triangle };

  // What can be chosen from the menu
  struct Choice {
    const char* name;
    Folio::ShapeKind kind;
    Wave wave;
  };
  static const Choice kChoices[];

  // A shape on the page, or on its way there
  struct Drawing {
    size_t choice = 0;
    Folio::Point2D from, to;       // The drag. A wave runs from one to the other.
    Folio::ShapeDefinition shape;  // Its kind is None for a wave
  };

  Page& m_page;
  const Folio::Brush& m_brush;       // For the outline
  const Folio::InfillStyle& m_fill;  // For the inside

  size_t m_choice = 1;
  Folio::ShapeDefinition m_details;  // Sides, corners and angle. Its place and size are not used.
  bool m_fromMiddle = false;
  bool m_isEven = false;  // As wide as it is high
  bool m_hasOutline = true;
  float m_waveHeightMm = 20.0f;  // From top to bottom
  float m_waveLengthMm = 20.0f;

  bool m_isDown = false;
  Drawing m_drawing;
  Drawing m_last;
  std::weak_ptr<const PageStroke> m_onPage;  // m_last

  void Drag(Folio::Point2D to);
  [[nodiscard]] Folio::Stroke MakeStroke(const Drawing& drawing) const;
  [[nodiscard]] Folio::InfillStyle GetFill() const;

 public:
  ShapeTool(Page& page, const Folio::Brush& brush, const Folio::InfillStyle& fill);

  [[nodiscard]] const char* GetName() const override { return "Shape"; }
  void Down(const Folio::StylusInputPoint& sample, double zoom) override;
  void Move(const Folio::StylusInputPoint& sample) override;
  void Up() override;
  void Cancel() override;
  void Draw(Screen& screen, Folio::Point2D pointer, double nowSec) override;

  // Returns true if the last shape should be made again, see Redraw
  bool ShowSettings();
  // Makes the last shape again, with the brush, fill and settings of now
  void Redraw();

  // The last shape. Nothing after it was erased or undone.
  [[nodiscard]] std::shared_ptr<const PageStroke> GetLast() const { return m_onPage.lock(); }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_SHAPE_TOOL_HPP_
