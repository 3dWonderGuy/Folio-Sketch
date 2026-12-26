// Decides what a touch means:
//
//   pen, or left mouse button    uses the chosen tool
//   two fingers                  move and zoom the page
//   scrolling                    zooms
//   middle mouse button          moves the page
//   Shift                        moves the page: scroll, or drag with the left button. For a
//                                touchpad, which has no middle button.
//
// Fingers never draw, and are ignored while the pen is down, so a resting palm does nothing.

#ifndef FOLIO_INSPECTOR_INPUT_HPP_
#define FOLIO_INSPECTOR_INPUT_HPP_

#include <SDL3/SDL.h>

#include <map>

#include "folio_sketch.hpp"
#include "inspector/panel.hpp"
#include "inspector/tools/tool.hpp"
#include "inspector/view.hpp"

namespace Inspector {

class Input {
 private:
  enum class Device { None, Mouse, Pen };
  struct Finger {
    float x = 0.0f, y = 0.0f;
  };

  View& m_view;
  const Panel& m_panel;

  Device m_using = Device::None;  // What the tool is being used with now
  Tool* m_tool = nullptr;         // The tool of this gesture. Kept if another one is chosen.
  float m_x = 0.0f, m_y = 0.0f;   // Where the pen or mouse is, pixels

  // The pen reports these apart from its place, so the latest are kept
  float m_pressure = -1.0f;
  float m_tiltX = 0.0f, m_tiltY = 0.0f;  // Radians

  bool m_isPanning = false;  // Dragging the page with the mouse
  std::map<SDL_FingerID, Finger> m_fingers;

  // The current place as a sample for the tool
  [[nodiscard]] Folio::StylusInputPoint MakeSample(Uint64 timeNs) const;

  void Start(Device device, Tool& tool, Uint64 timeNs);
  void Continue(Device device, Uint64 timeNs);
  void Finish(Device device);

  void ProcessMouse(const SDL_Event& event, Tool& tool);
  void ProcessPen(const SDL_Event& event, Tool& tool);
  void ProcessFinger(const SDL_Event& event);

 public:
  Input(View& view, const Panel& panel) : m_view(view), m_panel(panel) {}

  void Process(const SDL_Event& event, Tool& tool);

  // Stops the gesture without a result
  void Cancel();

  [[nodiscard]] bool IsToolInUse() const { return m_using != Device::None; }
  [[nodiscard]] Folio::Point2D GetPointer() const { return m_view.ToPage(m_x, m_y); }
  [[nodiscard]] bool IsPointerOnPage() const { return !m_panel.Covers(m_x, m_y); }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_INPUT_HPP_
