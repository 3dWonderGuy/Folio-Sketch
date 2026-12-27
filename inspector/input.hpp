// Decides what a touch means:
//
//   pen, or left mouse button    uses the chosen tool
//   two fingers                  move and zoom the page
//   scrolling                    zooms
//   middle mouse button          moves the page
//   Shift                        moves the page: scroll, or drag with the left button. For a
//                                touchpad, which has no middle button.
//
// When the pen lifts, the stroke waits for a moment before it ends, see input_settings.hpp.
//
// Fingers never draw, and are ignored while the pen is down, so a resting palm does nothing.

#ifndef FOLIO_INSPECTOR_INPUT_HPP_
#define FOLIO_INSPECTOR_INPUT_HPP_

#include <SDL3/SDL.h>

#include <map>
#include <vector>

#include "folio_sketch.hpp"
#include "inspector/input_settings.hpp"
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
  const InputSettings& m_settings;

  Device m_using = Device::None;  // What the tool is being used with now
  Tool* m_tool = nullptr;         // The tool of this gesture. Kept if another one is chosen.
  float m_x = 0.0f, m_y = 0.0f;   // Where the pen or mouse is, pixels

  // The pen reports these apart from its place, so the latest are kept
  float m_pressure = -1.0f;
  float m_writingPressure = 0.0f;        // Of the last sample sent to the tool
  float m_tiltX = 0.0f, m_tiltY = 0.0f;  // Radians

  // The pen has lifted, but may come back to go on with the stroke
  bool m_isLifted = false;
  Uint64 m_liftedNs = 0;
  float m_liftedPressure = 0.0f;                       // The last before it lifted
  std::vector<Folio::StylusInputPoint> m_whileLifted;  // Where it went since, above the glass

  bool m_isPanning = false;  // Dragging the page with the mouse
  std::map<SDL_FingerID, Finger> m_fingers;

  // The current place as a sample for the tool
  [[nodiscard]] Folio::StylusInputPoint MakeSample(Uint64 timeNs) const;

  void Start(Device device, Tool& tool, Uint64 timeNs);
  void Continue(Device device, Uint64 timeNs);
  void Finish(Device device);

  [[nodiscard]] bool IsLiftedTooLong(Uint64 timeNs) const;
  void GoOnAfterLift(Uint64 timeNs);

  void ProcessMouse(const SDL_Event& event, Tool& tool);
  void ProcessPen(const SDL_Event& event, Tool& tool);
  void ProcessFinger(const SDL_Event& event);

 public:
  Input(View& view, const Panel& panel, const InputSettings& settings)
      : m_view(view), m_panel(panel), m_settings(settings) {}

  void Process(const SDL_Event& event, Tool& tool);

  // Ends the stroke if the pen did not come back in time. Call it often, after the events.
  void EndLiftedStroke(Uint64 nowNs);

  // Stops the gesture without a result
  void Cancel();

  // Also while the pen is lifted but may come back
  [[nodiscard]] bool IsToolInUse() const { return m_using != Device::None; }
  [[nodiscard]] bool IsPenLifted() const { return m_isLifted; }
  [[nodiscard]] Folio::Point2D GetPointer() const { return m_view.ToPage(m_x, m_y); }
  [[nodiscard]] bool IsPointerOnPage() const { return !m_panel.Covers(m_x, m_y); }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_INPUT_HPP_
