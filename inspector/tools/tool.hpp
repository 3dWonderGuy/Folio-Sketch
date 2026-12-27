// What every tool can do. Input calls these; a tool does not know whether a pen or a mouse is used.

#ifndef FOLIO_INSPECTOR_TOOL_HPP_
#define FOLIO_INSPECTOR_TOOL_HPP_

#include "folio_sketch.hpp"
#include "inspector/screen.hpp"

namespace Inspector {

class Tool {
 public:
  virtual ~Tool() = default;

  [[nodiscard]] virtual const char* GetName() const = 0;

  // One gesture: Down, any number of Moves, then Up or Cancel. Places are in mm on the page.
  virtual void Down(const Folio::StylusInputPoint& sample, double zoom) = 0;
  virtual void Move(const Folio::StylusInputPoint& sample) = 0;
  virtual void Up() = 0;
  virtual void Cancel() = 0;  // As if the gesture never happened

  // The pen lifted, but may come back in a moment. Then follows Return and more Moves, or Up.
  virtual void Lift() {}
  virtual void Return() {}

  // What to show on top of the page. `pointer` is where the pen or mouse is, also when it is up.
  virtual void Draw(Screen& screen, Folio::Point2D pointer, double nowSec) = 0;
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_TOOL_HPP_
