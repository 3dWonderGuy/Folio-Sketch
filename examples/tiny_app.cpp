// The smallest app that writes: one window, one page.
//
//   Left button or pen   write
//   Right button         erase
//   Ctrl+Z               take the last stroke away
//   S                    save the page as page.svg
//
// The ink comes from folio_sketch.hpp and is drawn with SDL GPU by folio_backends. To keep it
// short, every frame draws the whole page. A real app keeps finished strokes in a picture, as
// inspector/screen.cpp does.

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <fstream>
#include <span>
#include <utility>
#include <vector>

#include "folio_backends/sdl_gpu/sdl_gpu_presenter.hpp"
#include "folio_sketch.hpp"

namespace {

constexpr float kPixelsPerMm = 4.0f;
constexpr double kEraserMm = 2.0;

class TinyApp {
 private:
  Folio::Pen m_pen;
  Folio::Brush m_brush = Folio::GetBrush(Folio::BrushPreset::FountainPen);
  std::vector<Folio::Stroke> m_strokes;
  float m_pressure = 0.5f;  // A pen reports it apart from its place. A mouse has none.

  // Where the pen is on the page, mm
  Folio::StylusInputPoint MakeSample(float x, float y, Uint64 timeNs) const {
    Folio::StylusInputPoint sample;
    sample.x = x / kPixelsPerMm;
    sample.y = y / kPixelsPerMm;
    sample.pressure = m_pressure;
    sample.timestampSec = static_cast<double>(timeNs) * 1e-9;
    return sample;
  }

  void Erase(float x, float y, float dx, float dy) {
    const Folio::Point2D to{x / kPixelsPerMm, y / kPixelsPerMm};
    const Folio::Point2D from{(x - dx) / kPixelsPerMm, (y - dy) / kPixelsPerMm};
    std::vector<Folio::Stroke> left;
    for (const Folio::Stroke& stroke : m_strokes) {
      for (Folio::Stroke& piece : Folio::Erase(stroke, from, to, kEraserMm)) {
        left.push_back(std::move(piece));
      }
    }
    m_strokes = std::move(left);
  }

  void PenUp() {
    if (m_pen.IsDown()) m_strokes.push_back(m_pen.Up());
  }

  void SaveSvg() const {
    std::ofstream file("page.svg");
    file << "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 300 200'>\n";
    for (const Folio::Stroke& stroke : m_strokes) {
      for (const Folio::OutlineLayer& layer : Folio::DrawVector(stroke)) {
        file << "<g opacity='" << layer.opacity * stroke.brush.opacity << "'>";
        for (const Folio::OutlinePart& part : layer.parts) {
          file << "<path fill='rgb(" << int{part.color.r} << ',' << int{part.color.g} << ','
               << int{part.color.b} << ")' d='" << part.path.toSvgPath() << "'/>";
        }
        file << "</g>\n";
      }
    }
    file << "</svg>\n";
  }

 public:
  void ProcessEvent(const SDL_Event& event) {
    switch (event.type) {
      case SDL_EVENT_PEN_AXIS:
        if (event.paxis.axis == SDL_PEN_AXIS_PRESSURE) m_pressure = event.paxis.value;
        break;
      case SDL_EVENT_PEN_DOWN:
        m_pen.Down(MakeSample(event.ptouch.x, event.ptouch.y, event.ptouch.timestamp), m_brush);
        break;
      case SDL_EVENT_PEN_MOTION:
        if (m_pen.IsDown())
          m_pen.Move(MakeSample(event.pmotion.x, event.pmotion.y, event.pmotion.timestamp));
        break;
      case SDL_EVENT_PEN_UP:
        PenUp();
        break;

      // SDL also reports a pen as a mouse. Those events are left out, or it would write twice.
      case SDL_EVENT_MOUSE_BUTTON_DOWN:
        if (event.button.which == SDL_PEN_MOUSEID) break;
        m_pressure = 0.5f;
        if (event.button.button == SDL_BUTTON_LEFT)
          m_pen.Down(MakeSample(event.button.x, event.button.y, event.button.timestamp), m_brush);
        else
          Erase(event.button.x, event.button.y, 0.0f, 0.0f);
        break;
      case SDL_EVENT_MOUSE_MOTION:
        if (event.motion.which == SDL_PEN_MOUSEID) break;
        if (m_pen.IsDown())
          m_pen.Move(MakeSample(event.motion.x, event.motion.y, event.motion.timestamp));
        else if (event.motion.state & SDL_BUTTON_RMASK)
          Erase(event.motion.x, event.motion.y, event.motion.xrel, event.motion.yrel);
        break;
      case SDL_EVENT_MOUSE_BUTTON_UP:
        if (event.button.which != SDL_PEN_MOUSEID) PenUp();
        break;

      case SDL_EVENT_KEY_DOWN:
        if (event.key.key == SDLK_S) SaveSvg();
        if (event.key.key == SDLK_Z && (event.key.mod & SDL_KMOD_CTRL) && !m_strokes.empty())
          m_strokes.pop_back();
        break;
      default:
        break;
    }
  }

  void Draw(SDL_Window* window, Folio::Backends::SdlGpuPresenter& presenter) {
    std::vector<Folio::Ink> inks;
    for (const Folio::Stroke& stroke : m_strokes) inks.push_back(Folio::Draw(stroke));
    if (m_pen.IsDown()) inks.push_back(m_pen.Frame(static_cast<double>(SDL_GetTicksNS()) * 1e-9));

    std::vector<Folio::Backends::InkBatch> batches(inks.size());
    for (size_t i = 0; i < inks.size(); ++i) {
      const Folio::Brush& brush = i < m_strokes.size() ? m_strokes[i].brush : m_brush;
      batches[i].capsules = inks[i].capsules;
      batches[i].coatEnds = inks[i].coatEnds;
      batches[i].coats = brush.coats;
      batches[i].brush = {brush.opacity, brush.grain, brush.grainScale, brush.unionOverlap};
    }

    SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(presenter.GetDevice());
    if (!commands) return;
    SDL_GPUTexture* display = nullptr;  // Stays null while the window is minimized
    Uint32 width = 0, height = 0;
    if (SDL_WaitAndAcquireGPUSwapchainTexture(commands, window, &display, &width, &height) &&
        display) {
      const SDL_FColor paper{1.0f, 1.0f, 1.0f, 1.0f};
      const float pixelsPerMm = kPixelsPerMm * SDL_GetWindowPixelDensity(window);
      presenter.RenderBatches(commands, display, width, height, {0.0f, 0.0f, pixelsPerMm}, batches,
                              &paper);
    }
    SDL_SubmitGPUCommandBuffer(commands);
  }

  // While the pen is down the ink can change without an event, so it is drawn on every refresh
  [[nodiscard]] bool IsWriting() const { return m_pen.IsDown(); }
};

}  // namespace

int main(int, char**) {
  if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
  SDL_Window* window = SDL_CreateWindow("Tiny Folio app", 1200, 800,
                                        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  int result = 1;
  {
    Folio::Backends::SdlGpuPresenter presenter;
    if (window && presenter.Init(window)) {
      presenter.SetPresentModeLowLatency(false);  // One frame for each refresh of the screen
      TinyApp app;
      bool isRunning = true;
      while (isRunning) {
        app.Draw(window, presenter);
        SDL_Event event;
        bool hasEvent = app.IsWriting() ? SDL_PollEvent(&event) : SDL_WaitEvent(&event);
        while (hasEvent) {
          if (event.type == SDL_EVENT_QUIT) isRunning = false;
          app.ProcessEvent(event);
          hasEvent = SDL_PollEvent(&event);
        }
      }
      result = 0;
    }
  }
  SDL_DestroyWindow(window);
  SDL_Quit();
  return result;
}
