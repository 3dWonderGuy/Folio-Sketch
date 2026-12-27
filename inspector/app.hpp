// Holds all the parts and connects them: events go to Input, and every frame shows the page, the
// tool and the panel.

#ifndef FOLIO_INSPECTOR_APP_HPP_
#define FOLIO_INSPECTOR_APP_HPP_

#include <SDL3/SDL.h>

#include <cstddef>
#include <cstdint>

#include "inspector/input.hpp"
#include "inspector/input_settings.hpp"
#include "inspector/latency.hpp"
#include "inspector/live_data.hpp"
#include "inspector/live_ink.hpp"
#include "inspector/page.hpp"
#include "inspector/painter.hpp"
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
  LiveInk m_liveInk;
  Folio::Ink m_live;  // What it shows. Kept so that its memory is used again.

  PenTool m_pen{m_page};
  EraserTool m_eraser{m_page};

  Latency m_latency;
  Playback m_playback;
  InputSettings m_inputSettings;
  Inspected m_inspected{m_page,          m_pen,   m_pen.GetRecording(), m_latency, m_playback,
                        m_inputSettings, m_screen};
  Panel m_panel{m_inspected, m_eraser, m_view};
  PerformanceTab* m_performance;  // Belongs to the panel
  Input m_input{m_view, m_panel, m_inputSettings};

  bool m_isDark = false;  // What the screen shows now
  double m_workMs = 0.0;  // Spent on events since the last frame
  double m_refreshMs;     // Between two refreshes of the screen

  void ApplyTheme(bool isDark);
  void ProcessKey(const SDL_KeyboardEvent& key);

  // Puts this ink and the marks of the tab straight on the screen
  void DrawStraight(const Folio::Ink& ink, double nowSec);
  // The stroke written that way is on the page now
  void FinishLiveInk(double nowSec);

 public:
  // `scale` is how large the system shows things: 1 on an ordinary screen. `pixelsPerMm` is how
  // large a millimeter on the page is at 100%.
  App(SDL_Window* window, Painter& painter, float scale, double pixelsPerMm);
  App(const App&) = delete;  // Its parts point to each other
  App& operator=(const App&) = delete;

  void ProcessEvent(const SDL_Event& event);

  // Makes one frame, ready for the UI library to put on the screen. Returns when to make the next.
  Pace Frame(double nowSec);

  // Puts the stroke being written straight on the screen, if that is possible. Returns false if a
  // frame has to show it. Call it after the events.
  bool DrawLiveInk(double nowSec);
  [[nodiscard]] LiveInk& GetLiveInk() { return m_liveInk; }

  // Tell it when the frame is drawn, to measure the latency. See Latency for `frameId`.
  void FrameIsDrawn(uint64_t frameId = 0);
  [[nodiscard]] Latency& GetLatency() { return m_latency; }
  [[nodiscard]] bool IsWriting() const { return m_input.IsToolInUse(); }

  [[nodiscard]] const Page& GetPage() const { return m_page; }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_APP_HPP_
