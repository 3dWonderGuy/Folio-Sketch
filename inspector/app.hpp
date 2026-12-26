// Holds all the parts and connects them: events go to Input, and every frame shows the page, the
// tool and the panel.

#ifndef FOLIO_INSPECTOR_APP_HPP_
#define FOLIO_INSPECTOR_APP_HPP_

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>

#include "inspector/input.hpp"
#include "inspector/latency.hpp"
#include "inspector/live_data.hpp"
#include "inspector/page.hpp"
#include "inspector/panel.hpp"
#include "inspector/playback.hpp"
#include "inspector/screen.hpp"
#include "inspector/tabs/performance_tab.hpp"
#include "inspector/tools/eraser_tool.hpp"
#include "inspector/tools/pen_tool.hpp"
#include "inspector/view.hpp"

namespace Inspector {

// When the next frame is needed
enum class Pace {
  Still,    // Only after an event
  Effects,  // Something moves by itself: calmly is good enough
  Fastest,  // The pen is down, or a test runs: on every refresh of the screen
};

class App {
 private:
  float m_scale;
  View m_view;
  Page m_page;
  Screen m_screen;

  PenTool m_pen{m_page};
  EraserTool m_eraser{m_page};

  Latency m_latency;
  Playback m_playback;
  Inspected m_inspected{m_page, m_pen, m_pen.GetRecording(), m_latency, m_playback};
  Panel m_panel{m_inspected, m_eraser, m_view};
  PerformanceTab* m_performance;  // Belongs to the panel
  Input m_input{m_view, m_panel};

  bool m_isDark = false;  // What the screen shows now
  double m_workMs = 0.0;  // Spent on events since the last frame

  void ApplyTheme(bool isDark);
  void ProcessKey(const SDL_KeyboardEvent& key);

 public:
  // `scale` is how large the system shows things: 1 on an ordinary screen. `pixelsPerMm` is how
  // large a millimeter on the page is at 100%.
  App(float scale, double pixelsPerMm);
  App(const App&) = delete;  // Its parts point to each other
  App& operator=(const App&) = delete;

  void ProcessEvent(const SDL_Event& event);

  // Makes one frame, ready for the UI library to put on the screen. Returns when to make the next.
  Pace Frame(double nowSec);

  // Tell it when the frame is drawn, to measure the latency. See Latency for `frameId`.
  void FrameIsDrawn(uint64_t frameId = 0);
  [[nodiscard]] Latency& GetLatency() { return m_latency; }
  [[nodiscard]] bool IsWriting() const { return m_input.IsToolInUse(); }

  [[nodiscard]] const Page& GetPage() const { return m_page; }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_APP_HPP_
