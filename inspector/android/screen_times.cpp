#include "inspector/android/screen_times.hpp"

#include "inspector/android/clock.hpp"

namespace Inspector {

ScreenTimes::ScreenTimes()
    : m_getNextFrameId(reinterpret_cast<PFNEGLGETNEXTFRAMEIDANDROIDPROC>(
          eglGetProcAddress("eglGetNextFrameIdANDROID"))),
      m_isTimeSupported(reinterpret_cast<PFNEGLGETFRAMETIMESTAMPSUPPORTEDANDROIDPROC>(
          eglGetProcAddress("eglGetFrameTimestampSupportedANDROID"))),
      m_getFrameTimes(reinterpret_cast<PFNEGLGETFRAMETIMESTAMPSANDROIDPROC>(
          eglGetProcAddress("eglGetFrameTimestampsANDROID"))) {}

void ScreenTimes::UseCurrentSurface() {
  m_display = eglGetCurrentDisplay();
  m_surface = eglGetCurrentSurface(EGL_DRAW);
  m_isSupported = m_getNextFrameId && m_isTimeSupported && m_getFrameTimes &&
                  m_isTimeSupported(m_display, m_surface, EGL_DISPLAY_PRESENT_TIME_ANDROID) &&
                  eglSurfaceAttrib(m_display, m_surface, EGL_TIMESTAMPS_ANDROID, EGL_TRUE);
}

uint64_t ScreenTimes::GetNextFrameId() {
  // Android makes a new surface when the app comes back from the background
  if (eglGetCurrentSurface(EGL_DRAW) != m_surface) UseCurrentSurface();

  EGLuint64KHR id = 0;
  return m_isSupported && m_getNextFrameId(m_display, m_surface, &id) ? id : 0;
}

double ScreenTimes::GetShownSec(uint64_t frameId) const {
  const EGLint name = EGL_DISPLAY_PRESENT_TIME_ANDROID;
  EGLnsecsANDROID timeNs = EGL_TIMESTAMP_INVALID_ANDROID;
  // Fails for old frames, because Android remembers only the last few
  if (!m_getFrameTimes(m_display, m_surface, frameId, 1, &name, &timeNs)) return -1.0;
  if (timeNs == EGL_TIMESTAMP_PENDING_ANDROID) return 0.0;
  if (timeNs == EGL_TIMESTAMP_INVALID_ANDROID) return -1.0;
  return static_cast<double>(ToSdlTime(timeNs)) * 1e-9;
}

}  // namespace Inspector
