// Zero latency: shows the stroke being written without waiting for a frame.
//
// Normally an app draws a whole frame, hands it over, and the frame then waits in a queue until the
// screen takes it. That wait is most of the delay between the pen and the ink. The front layer is
// one picture that lies over the window and that the screen reads all the time. What is drawn in it
// appears the next time the screen passes that spot, with no frame and no queue.
//
//   Folio::Backends::FrontLayer front;
//   front.Init(nativeWindow, widthPx, heightPx);     // Once, with a current OpenGL context
//
//   front.Draw(renderer, live, view, look, coats);   // For every pen sample
//   front.Finish();                                  // Pen up. Now draw the stroke on the page.
//   front.HandOver();                                // Right before that frame is swapped
//   front.Hide();                                    // When nobody has written for a while
//
// There are two of these layers, used in turn. A finished stroke stays on its layer until the page
// shows it, and the system changes both at the same moment, so the ink does not blink. A new
// stroke can start on the other layer meanwhile.
//
// Because the screen reads while we draw, nothing half done may ever be in the picture. So the ink
// is first drawn in a hidden copy, and only the part that changed is then copied over at once.
//
// The page is not under the ink here but in another layer, so ink that mixes with the page, to
// darken or brighten it, cannot be shown this way. See CanShow.
//
// Only Android has this for now, from version 13 on. Elsewhere Init returns false, and the app
// draws the live stroke in its frames as before.

#ifndef FOLIO_BACKENDS_COMMON_FRONT_LAYER_HPP_
#define FOLIO_BACKENDS_COMMON_FRONT_LAYER_HPP_

#include <cstdint>
#include <span>
#include <vector>

#include "folio_backends/common/gl_capsule_renderer.hpp"

struct AHardwareBuffer;
struct ASurfaceControl;

namespace Folio::Backends {

// A part of the window in pixels, from the top left. Empty if x1 is not more than x0, or y1 not
// more than y0.
struct PixelBox {
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  [[nodiscard]] bool IsEmpty() const { return x0 >= x1 || y0 >= y1; }
};

// Not thread safe. Use it, and destroy it, where its OpenGL context is current.
class FrontLayer {
 private:
  struct Layer {
    ASurfaceControl* control = nullptr;  // What the system shows over the window
    AHardwareBuffer* memory = nullptr;   // The picture in it, read by the screen
    void* image = nullptr;               // The same picture, for OpenGL
    unsigned int picture = 0;
    unsigned int framebuffer = 0;  // Draws in it
    bool isShown = false;
    PixelBox box;  // Where there is ink in it
  };
  Layer m_layers[2];
  int m_current = 0;           // The one for the stroke being written, or the next stroke
  bool m_hasFinished = false;  // The other one has a stroke that the page does not show yet

  unsigned int m_copy = 0;  // The framebuffer of the hidden copy
  unsigned int m_copyPicture = 0;
  int m_width = 0;
  int m_height = 0;

  // What the current layer shows of the stroke being written, to find out what changed
  std::vector<CapsuleInstance> m_drawn;
  std::vector<uint32_t> m_drawnEnds;

  bool MakeLayer(void* nativeWindow, Layer& layer) const;
  void DeleteLayer(Layer& layer) const;
  // Where `capsules` differ from m_drawn
  [[nodiscard]] PixelBox FindChange(std::span<const CapsuleInstance> capsules,
                                    std::span<const uint32_t> coatEnds, const CanvasTransform& view,
                                    float marginPx) const;
  void Clear(unsigned int framebuffer, const PixelBox& box) const;
  void Show(Layer& layer) const;  // Also tells the system that its picture changed

 public:
  FrontLayer() = default;
  ~FrontLayer() { Shutdown(); }
  FrontLayer(const FrontLayer&) = delete;
  FrontLayer& operator=(const FrontLayer&) = delete;

  // Lays the picture over a window: an ANativeWindow on Android. Returns false if this device
  // cannot do it; the log then says why. Call it again when the window is replaced or resized.
  bool Init(void* nativeWindow, int widthPx, int heightPx);
  void Shutdown();
  [[nodiscard]] bool IsReady() const { return m_layers[1].control != nullptr; }

  // Whether ink of this brush looks the same here as on the page
  [[nodiscard]] static bool CanShow(const CapsuleBrush& brush,
                                    std::span<const BrushCoatSpec> coats);

  // Shows the stroke as it is now. Only what changed since the last call is drawn, so a long stroke
  // is as fast as a short one. The arguments are as in GlCapsuleRenderer::Render. Outside `limit`
  // nothing is drawn: use it to keep the ink off your buttons, because this layer is above them.
  void Draw(GlCapsuleRenderer& renderer, std::span<const CapsuleInstance> capsules,
            std::span<const uint32_t> coatEnds, const CanvasTransform& view,
            const CapsuleBrush& brush, std::span<const BrushCoatSpec> coats, const PixelBox& limit);

  // The pen lifted. The stroke stays here until HandOver.
  void Finish();
  // Call it right before swapping the first frame that has the finished stroke on the page. The
  // system then shows that frame and takes the stroke away here at the same moment. Does nothing if
  // no stroke was finished.
  void HandOver();
  // Takes everything off the screen, which saves some power. Draw brings it back.
  void Hide();

  [[nodiscard]] bool IsShown() const { return m_layers[0].isShown || m_layers[1].isShown; }
};

}  // namespace Folio::Backends

#endif  // FOLIO_BACKENDS_COMMON_FRONT_LAYER_HPP_
