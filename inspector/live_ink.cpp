#include "inspector/live_ink.hpp"

namespace Inspector {

void LiveInk::Prepare() {
  if (!m_isDrawing) FollowWindow();
}

void LiveInk::FollowWindow() {
#ifdef __ANDROID__
  void* native = SDL_GetPointerProperty(SDL_GetWindowProperties(m_window),
                                        SDL_PROP_WINDOW_ANDROID_WINDOW_POINTER, nullptr);
#else
  void* native = nullptr;
#endif
  int width = 0, height = 0;
  SDL_GetWindowSizeInPixels(m_window, &width, &height);
  if (native == m_nativeWindow && width == m_width && height == m_height) return;
  m_nativeWindow = native;
  m_width = width;
  m_height = height;
  m_front.Init(native, width, height);
}

bool LiveInk::CanDraw(const Folio::Brush& brush) const {
  return m_front.IsReady() &&
         Folio::Backends::FrontLayer::CanShow(Look(brush).ForRenderer(), brush.coats);
}

void LiveInk::Draw(Screen& screen, const Folio::Ink& ink, const Folio::Brush& brush,
                   const Folio::Backends::PixelBox& limit, double nowSec) {
  auto* renderer = screen.GetPainter().GetFrontRenderer();
  if (!renderer) return;
  m_front.Draw(*renderer, ink.capsules, ink.coatEnds, screen.GetTransform(),
               Look(brush).ForRenderer(), brush.coats, limit);
  m_isDrawing = true;
  m_lastUsedSec = nowSec;
}

void LiveInk::Finish() {
  if (m_isDrawing) m_front.Finish();
  m_isDrawing = false;
}

void LiveInk::RestIfUnused(double nowSec) {
  constexpr double kRestSec = 1.0;
  if (!m_isDrawing && nowSec - m_lastUsedSec > kRestSec) m_front.Hide();
}

}  // namespace Inspector
