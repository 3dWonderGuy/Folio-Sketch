// How an app uses Folio-Sketch: a page you can write on.
//
// folio_sketch.hpp makes the ink. A renderer from folio_backends puts it on the screen; an app can
// use its own instead. There is no window here: your app calls these functions from its own events.

#include <vector>

#include "folio_backends/common/gl_capsule_renderer.hpp"
#include "folio_sketch.hpp"

namespace ExampleApp {

class Page {
 private:
  Folio::Pen m_pen;
  Folio::Brush m_brush = Folio::GetBrush(Folio::BrushPreset::FountainPen);
  std::vector<Folio::Stroke> m_strokes;  // Everything written so far
  Folio::Backends::GlCapsuleRenderer m_renderer;

 public:
  // Call both while the OpenGL context is current
  void Open() { m_renderer.Init(); }
  void Close() { m_renderer.Shutdown(); }

  // Pen events. Convert pixels to millimeters on the page first, and the time to seconds.
  void OnPenDown(const Folio::StylusInputPoint& sample, float zoom) {
    m_pen.Down(sample, m_brush, zoom);
  }

  void OnPenMove(const Folio::StylusInputPoint& sample) { m_pen.Move(sample); }

  void OnPenUp() {
    if (m_pen.IsDown()) m_strokes.push_back(m_pen.Up());
  }

  void OnPenCancelled() { m_pen.Cancel(); }

  // Every screen refresh. `nowSec` is on the same clock as the pen samples.
  //
  // A real app keeps the finished strokes in a picture and only adds new ones to it, instead of
  // drawing the whole page each time.
  void OnDraw(double nowSec, const Folio::Backends::CanvasTransform& view, int widthPx,
              int heightPx) {
    for (const Folio::Stroke& stroke : m_strokes) {
      Show(Folio::Draw(stroke, nowSec), stroke.brush, view, widthPx, heightPx);
    }

    if (m_pen.IsDown()) Show(m_pen.Frame(nowSec), m_brush, view, widthPx, heightPx);
  }

 private:
  void Show(const Folio::Ink& ink, const Folio::Brush& brush,
            const Folio::Backends::CanvasTransform& view, int widthPx, int heightPx) {
    const Folio::Backends::CapsuleBrush look{
        .opacity = brush.opacity,
        .grain = brush.grain,
        .grainScale = brush.grainScale,
        .unionOverlap = brush.unionOverlap || brush.opacity < 1.0f};
    m_renderer.RenderCoats(ink.capsules, ink.coatEnds, view, widthPx, heightPx, look,
                           /*singlePassWet=*/false, /*surfaceTransform=*/nullptr, brush.coats);
  }
};

}  // namespace ExampleApp
