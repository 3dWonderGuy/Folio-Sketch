// Zero latency for the stroke being written and the marks of the tab on it. They go straight to the
// screen after every pen sample, through the front layer of folio_backends, instead of waiting for
// the next frame. Frames are then only needed for the panel, so they come less often.
//
// When the pen lifts, the page draws the stroke as usual, and the front layer lets go of it at the
// moment that frame is shown.
//
// It is always on where it is possible. To feel slower ink, there is the simulated latency in the
// Modeler tab. The frames show the live stroke only where this cannot: on the desktop, before
// Android 13, and for coats that darken or brighten what is below them.

#ifndef FOLIO_INSPECTOR_LIVE_INK_HPP_
#define FOLIO_INSPECTOR_LIVE_INK_HPP_

#include <SDL3/SDL.h>

#include "folio_backends/common/front_layer.hpp"
#include "folio_sketch.hpp"
#include "inspector/screen.hpp"

namespace Inspector {

class LiveInk {
 private:
  SDL_Window* m_window;
  Folio::Backends::FrontLayer m_front;
  void* m_nativeWindow = nullptr;  // The one that m_front lies on
  int m_width = 0, m_height = 0;
  bool m_isDrawing = false;  // A stroke is being written here now

  double m_lastUsedSec = 0.0;

  void FollowWindow();  // Android makes a new window when the app comes back

 public:
  explicit LiveInk(SDL_Window* window) : m_window(window) {}

  // Whether this device has it. Known after the first stroke or call of Prepare.
  [[nodiscard]] bool IsPossible() const { return m_front.IsReady(); }

  // Call it while the pen is up, because it can take a moment
  void Prepare();

  // Whether a stroke with this brush can go this way
  [[nodiscard]] bool CanDraw(const Folio::Brush& brush) const;

  // Shows the stroke as it is now. Ink stays inside `limit`, away from the panel.
  void Draw(Screen& screen, const Folio::Ink& ink, const Folio::Brush& brush,
            const Folio::Backends::PixelBox& limit, double nowSec);
  // The pen lifted. The next frame must show the stroke.
  void Finish();
  [[nodiscard]] bool IsDrawing() const { return m_isDrawing; }

  // Call it right before every swap
  void BeforeSwap() { m_front.HandOver(); }

  // Takes the empty layer off the screen after a rest. While IsShown, call it now and then.
  void RestIfUnused(double nowSec);
  [[nodiscard]] bool IsShown() const { return m_front.IsShown(); }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_LIVE_INK_HPP_
