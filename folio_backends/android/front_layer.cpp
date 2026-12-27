// The front layer on Android. The system puts a layer over the window for us (ASurfaceControl), and
// we give it one picture (AHardwareBuffer), made in such a way that the screen may read it while
// the graphics chip draws in it. Google's own library for this, GLFrontBufferedRenderer, does the
// same, but it needs Java, a thread and an OpenGL context of its own.

#include "folio_backends/common/front_layer.hpp"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/hardware_buffer.h>
#include <android/native_window.h>
#include <android/surface_control.h>
#include <time.h>

// Needs the OpenGL header above it
#include <GLES2/gl2ext.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "folio_backends/common/log.hpp"

namespace Folio::Backends {
namespace {

constexpr const char* kPart = "Front layer";  // In the log

PixelBox Join(const PixelBox& a, const PixelBox& b) {
  if (a.IsEmpty()) return b;
  if (b.IsEmpty()) return a;
  return {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
}

PixelBox Overlap(const PixelBox& a, const PixelBox& b) {
  return {std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}

// marginPx: how far the ink can reach outside its true width
PixelBox FindBox(std::span<const CapsuleInstance> capsules, const CanvasTransform& view,
                 float marginPx) {
  if (capsules.empty()) return {};
  float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
  for (const CapsuleInstance& c : capsules) {
    const float radius = std::max(c.radii.x, c.radii.y);
    left = std::min({left, c.pointA.x - radius, c.pointB.x - radius});
    right = std::max({right, c.pointA.x + radius, c.pointB.x + radius});
    top = std::min({top, c.pointA.y - radius, c.pointB.y - radius});
    bottom = std::max({bottom, c.pointA.y + radius, c.pointB.y + radius});
  }
  // Never so far outside that it gets too large for an int
  const auto toPixel = [&](float mm, float pan, float margin) {
    return static_cast<int>(std::clamp(std::round(mm * view.zoom + pan + margin), -1e6f, 1e6f));
  };
  const float edge = marginPx + 0.5f;  // Rounded
  return {toPixel(left, view.panX, -edge), toPixel(top, view.panY, -edge),
          toPixel(right, view.panX, edge), toPixel(bottom, view.panY, edge)};
}

void MakeFramebuffer(unsigned int picture, unsigned int& framebuffer) {
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glGenFramebuffers(1, &framebuffer);
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, picture, 0);
}

}  // namespace

// -------------------------------------------------------------------------------------------------
// Start and stop
// -------------------------------------------------------------------------------------------------

bool FrontLayer::Init(void* nativeWindow, int widthPx, int heightPx) {
  Shutdown();
  if (!nativeWindow || widthPx <= 0 || heightPx <= 0) return false;
  m_width = widthPx;
  m_height = heightPx;

  GLint pictureBefore = 0, framebufferBefore = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &pictureBefore);
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebufferBefore);
  const bool isDone = MakeLayer(nativeWindow, m_layers[0]) && MakeLayer(nativeWindow, m_layers[1]);
  if (isDone) {
    glGenTextures(1, &m_copyPicture);
    glBindTexture(GL_TEXTURE_2D, m_copyPicture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, widthPx, heightPx);
    MakeFramebuffer(m_copyPicture, m_copy);
    for (const unsigned int framebuffer :
         {m_copy, m_layers[0].framebuffer, m_layers[1].framebuffer}) {
      Clear(framebuffer, {0, 0, m_width, m_height});
    }
  }
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(pictureBefore));
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(framebufferBefore));
  if (!isDone) {
    Shutdown();
    return false;
  }
  Log(LogLevel::Info, kPart, "ready: %d x %d pixels, %.1f MB", m_width, m_height,
      3.0 * 4.0 * m_width * m_height / (1024.0 * 1024.0));
  return true;
}

// If it fails, the log says why, and DeleteLayer cleans up what was made
bool FrontLayer::MakeLayer(void* nativeWindow, Layer& layer) const {
  const auto getNative = reinterpret_cast<PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC>(
      eglGetProcAddress("eglGetNativeClientBufferANDROID"));
  const auto createImage =
      reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
  const auto useImage = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
      eglGetProcAddress("glEGLImageTargetTexture2DOES"));
  if (!getNative || !createImage || !useImage || !eglGetProcAddress("eglPresentationTimeANDROID")) {
    Log(LogLevel::Warning, kPart, "not used: this version of OpenGL cannot do it");
    return false;
  }

  // The picture. FRONT_BUFFER is what allows the screen to read it while we draw; without it the
  // graphics chip might store it in a compressed way that is broken halfway through a change.
  AHardwareBuffer_Desc wanted{};
  wanted.width = static_cast<uint32_t>(m_width);
  wanted.height = static_cast<uint32_t>(m_height);
  wanted.layers = 1;
  wanted.format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM;
  wanted.usage = AHARDWAREBUFFER_USAGE_GPU_COLOR_OUTPUT | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                 AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY | AHARDWAREBUFFER_USAGE_FRONT_BUFFER;
  if (!AHardwareBuffer_isSupported(&wanted) ||
      AHardwareBuffer_allocate(&wanted, &layer.memory) != 0) {
    layer.memory = nullptr;
    Log(LogLevel::Warning, kPart, "not used: this device has no pictures for it");
    return false;
  }

  constexpr EGLint kKeep[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
  layer.image = createImage(eglGetCurrentDisplay(), EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                            getNative(layer.memory), kKeep);
  glGenTextures(1, &layer.picture);
  glBindTexture(GL_TEXTURE_2D, layer.picture);
  if (layer.image) useImage(GL_TEXTURE_2D, layer.image);
  MakeFramebuffer(layer.picture, layer.framebuffer);
  if (!layer.image || glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
    Log(LogLevel::Warning, kPart, "not used: OpenGL cannot draw in the shared picture");
    return false;
  }

  layer.control = ASurfaceControl_createFromWindow(static_cast<ANativeWindow*>(nativeWindow),
                                                   "Folio front layer");
  if (!layer.control) Log(LogLevel::Warning, kPart, "not used: the system gives no layer");
  return layer.control != nullptr;
}

void FrontLayer::DeleteLayer(Layer& layer) const {
  if (layer.control) {
    // Letting go of a layer does not take it off the screen; having no parent does
    ASurfaceTransaction* change = ASurfaceTransaction_create();
    ASurfaceTransaction_reparent(change, layer.control, nullptr);
    ASurfaceTransaction_apply(change);
    ASurfaceTransaction_delete(change);
    ASurfaceControl_release(layer.control);
  }
  if (layer.framebuffer) glDeleteFramebuffers(1, &layer.framebuffer);
  if (layer.picture) glDeleteTextures(1, &layer.picture);
  if (layer.image) {
    const auto destroyImage =
        reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
    if (destroyImage) destroyImage(eglGetCurrentDisplay(), layer.image);
  }
  if (layer.memory) AHardwareBuffer_release(layer.memory);
  layer = {};
}

void FrontLayer::Shutdown() {
  for (Layer& layer : m_layers) DeleteLayer(layer);
  if (m_copy) {
    glDeleteFramebuffers(1, &m_copy);
    glDeleteTextures(1, &m_copyPicture);
  }
  m_copy = m_copyPicture = 0;
  m_width = m_height = 0;
  m_current = 0;
  m_hasFinished = false;
  m_drawn.clear();
  m_drawnEnds.clear();
}

// -------------------------------------------------------------------------------------------------
// Drawing
// -------------------------------------------------------------------------------------------------

bool FrontLayer::CanShow(const CapsuleBrush& brush, std::span<const BrushCoatSpec> coats) {
  const auto mixes = [](CoatBlendMode blend) {
    return blend == CoatBlendMode::Multiply || blend == CoatBlendMode::Add;
  };
  return !mixes(brush.blend) && std::none_of(coats.begin(), coats.end(), [&](const auto& coat) {
    return mixes(coat.blendMode);
  });
}

PixelBox FrontLayer::FindChange(std::span<const CapsuleInstance> capsules,
                                std::span<const uint32_t> coatEnds, const CanvasTransform& view,
                                float marginPx) const {
  // A stroke grows at its end, and so does each of its coats. So per coat, everything after the
  // first capsule that is different counts as changed.
  const size_t coats = std::max<size_t>({1, coatEnds.size(), m_drawnEnds.size()});
  const auto getCoat = [](std::span<const CapsuleInstance> all, std::span<const uint32_t> ends,
                          size_t i) -> std::span<const CapsuleInstance> {
    if (ends.empty()) return i == 0 ? all : all.subspan(all.size());
    if (i >= ends.size()) return all.subspan(all.size());
    const size_t start = i == 0 ? 0 : std::min<size_t>(ends[i - 1], all.size());
    return all.subspan(start, std::min<size_t>(ends[i], all.size()) - start);
  };
  PixelBox box;
  for (size_t i = 0; i < coats; ++i) {
    const auto before = getCoat(m_drawn, m_drawnEnds, i);
    const auto now = getCoat(capsules, coatEnds, i);
    const size_t shared = std::min(before.size(), now.size());
    size_t same = 0;
    while (same < shared && std::memcmp(&before[same], &now[same], sizeof(before[same])) == 0) {
      ++same;
    }
    box = Join(box, FindBox(before.subspan(same), view, marginPx));
    box = Join(box, FindBox(now.subspan(same), view, marginPx));
  }
  return box;
}

void FrontLayer::Draw(GlCapsuleRenderer& renderer, std::span<const CapsuleInstance> capsules,
                      std::span<const uint32_t> coatEnds, const CanvasTransform& view,
                      const CapsuleBrush& brush, std::span<const BrushCoatSpec> coats,
                      const PixelBox& limit) {
  if (!IsReady()) return;
  Layer& layer = m_layers[m_current];
  // A new stroke: take away the one that was here before the last
  if (m_drawn.empty() && !layer.box.IsEmpty()) {
    Clear(layer.framebuffer, layer.box);
    layer.box = {};
  }

  const PixelBox allowed = Overlap(limit, {0, 0, m_width, m_height});
  const PixelBox box =
      Overlap(FindChange(capsules, coatEnds, view, renderer.GetEdgeStyle().GetMarginPx()), allowed);
  m_drawn.assign(capsules.begin(), capsules.end());
  m_drawnEnds.assign(coatEnds.begin(), coatEnds.end());
  if (box.IsEmpty()) return;
  layer.box = Join(layer.box, box);

  GLint framebufferBefore = 0;
  GLint viewportBefore[4] = {};
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebufferBefore);
  glGetIntegerv(GL_VIEWPORT, viewportBefore);

  // Everything in the box again, on the hidden copy. In this picture the first row is the top one,
  // so a box has the same numbers here as in the window.
  Clear(m_copy, box);
  glBindFramebuffer(GL_FRAMEBUFFER, m_copy);
  glViewport(0, 0, m_width, m_height);
  glEnable(GL_SCISSOR_TEST);
  glScissor(box.x0, box.y0, box.x1 - box.x0, box.y1 - box.y0);
  renderer.Render(capsules, coatEnds, view, m_width, m_height, brush, coats);
  glDisable(GL_SCISSOR_TEST);

  // From there to the screen
  glBindFramebuffer(GL_READ_FRAMEBUFFER, m_copy);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, layer.framebuffer);
  glBlitFramebuffer(box.x0, box.y0, box.x1, box.y1, box.x0, box.y0, box.x1, box.y1,
                    GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(framebufferBefore));
  glViewport(viewportBefore[0], viewportBefore[1], viewportBefore[2], viewportBefore[3]);
  Show(layer);
}

void FrontLayer::Clear(unsigned int framebuffer, const PixelBox& box) const {
  GLint framebufferBefore = 0;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &framebufferBefore);
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glEnable(GL_SCISSOR_TEST);
  glScissor(box.x0, box.y0, box.x1 - box.x0, box.y1 - box.y0);
  glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  glDisable(GL_SCISSOR_TEST);
  glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(framebufferBefore));
}

void FrontLayer::Show(Layer& layer) const {
  // The screen may read the picture at any moment, so the ink has to be in it now, not when the
  // graphics chip gets round to it. It is little work, so this does not take long.
  glFinish();

  // The screen reads the same picture all the time. Handing it over again is only needed because
  // the system may otherwise think that nothing changed, and let the screen rest.
  ASurfaceTransaction* change = ASurfaceTransaction_create();
  ASurfaceTransaction_setBuffer(change, layer.control, layer.memory, -1);
  if (!layer.isShown) {
    ASurfaceTransaction_setZOrder(change, layer.control, 1);  // Above the window
    ASurfaceTransaction_setBufferTransparency(change, layer.control,
                                              ASURFACE_TRANSACTION_TRANSPARENCY_TRANSLUCENT);
    ASurfaceTransaction_setVisibility(change, layer.control, ASURFACE_TRANSACTION_VISIBILITY_SHOW);
    layer.isShown = true;
  }
  ASurfaceTransaction_apply(change);
  ASurfaceTransaction_delete(change);
}

// -------------------------------------------------------------------------------------------------
// From here to the page
// -------------------------------------------------------------------------------------------------

void FrontLayer::Finish() {
  if (m_drawn.empty()) return;
  m_drawn.clear();
  m_drawnEnds.clear();
  Clear(m_copy, m_layers[m_current].box);
  m_current = 1 - m_current;
  m_hasFinished = true;
}

void FrontLayer::HandOver() {
  if (!m_hasFinished) return;
  m_hasFinished = false;

  // Late enough for both changes to reach the system in time. The stroke is visible all the while,
  // so nobody notices this wait. The frame must be ready by then, hence glFinish.
  glFinish();
  constexpr int64_t kWaitNs = 20'000'000;
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  const int64_t showAtNs = static_cast<int64_t>(now.tv_sec) * 1'000'000'000 + now.tv_nsec + kWaitNs;
  const auto setFrameTime = reinterpret_cast<PFNEGLPRESENTATIONTIMEANDROIDPROC>(
      eglGetProcAddress("eglPresentationTimeANDROID"));
  setFrameTime(eglGetCurrentDisplay(), eglGetCurrentSurface(EGL_DRAW), showAtNs);

  Layer& finished = m_layers[1 - m_current];
  ASurfaceTransaction* change = ASurfaceTransaction_create();
  ASurfaceTransaction_setVisibility(change, finished.control, ASURFACE_TRANSACTION_VISIBILITY_HIDE);
  ASurfaceTransaction_setDesiredPresentTime(change, showAtNs);
  ASurfaceTransaction_apply(change);
  ASurfaceTransaction_delete(change);
  finished.isShown = false;
}

void FrontLayer::Hide() {
  if (!IsShown()) return;
  ASurfaceTransaction* change = ASurfaceTransaction_create();
  for (Layer& layer : m_layers) {
    ASurfaceTransaction_setVisibility(change, layer.control, ASURFACE_TRANSACTION_VISIBILITY_HIDE);
    layer.isShown = false;
  }
  ASurfaceTransaction_apply(change);
  ASurfaceTransaction_delete(change);
}

}  // namespace Folio::Backends
