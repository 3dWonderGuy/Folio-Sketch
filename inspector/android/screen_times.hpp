// Asks Android when a frame was really on the screen. A finished frame first waits in a queue, and
// only the system knows for how long.

#ifndef FOLIO_INSPECTOR_ANDROID_SCREEN_TIMES_HPP_
#define FOLIO_INSPECTOR_ANDROID_SCREEN_TIMES_HPP_

#include <EGL/egl.h>
#include <EGL/eglext.h>

#include <cstdint>

namespace Inspector {

class ScreenTimes {
 private:
  EGLDisplay m_display = EGL_NO_DISPLAY;
  EGLSurface m_surface = EGL_NO_SURFACE;
  bool m_isSupported = false;

  PFNEGLGETNEXTFRAMEIDANDROIDPROC m_getNextFrameId = nullptr;
  PFNEGLGETFRAMETIMESTAMPSUPPORTEDANDROIDPROC m_isTimeSupported = nullptr;
  PFNEGLGETFRAMETIMESTAMPSANDROIDPROC m_getFrameTimes = nullptr;

  void UseCurrentSurface();

 public:
  ScreenTimes();

  // The number of the frame that the next swap hands over. Call it right before the swap. 0 if this
  // device does not tell when frames are shown.
  [[nodiscard]] uint64_t GetNextFrameId();

  // When the frame was on the screen, in seconds on SDL's clock. 0 if that is not known yet, and
  // negative if it never will be, such as for a frame that was skipped.
  [[nodiscard]] double GetShownSec(uint64_t frameId) const;
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_ANDROID_SCREEN_TIMES_HPP_
