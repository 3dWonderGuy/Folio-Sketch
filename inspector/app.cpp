#include "inspector/app.hpp"

#include <imgui.h>

#include <memory>
#include <utility>

#include "inspector/stopwatch.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

// For tabs that show only marks, and not the ink that would hide them
const Folio::Brush kNoBrush;

// On the clock of the pen samples
double GetNowSec() { return static_cast<double>(SDL_GetTicksNS()) * 1e-9; }

// 60 Hz if the system does not tell
double GetRefreshMs(SDL_Window* window) {
  const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
  return 1000.0 / (mode && mode->refresh_rate > 0.0f ? mode->refresh_rate : 60.0f);
}

}  // namespace

App::App(SDL_Window* window, Painter& painter, float scale, double pixelsPerMm)
    : m_scale(scale), m_screen(painter), m_liveInk(window), m_refreshMs(GetRefreshMs(window)) {
  m_view.pixelsPerMm = pixelsPerMm;
  ApplyTheme(m_panel.IsDark());

  // The tabs, in the order of their buttons
  m_panel.AddTab(MakeModelerTab(m_inspected));
  m_panel.AddTab(MakeWidthTab(m_inspected));
  m_panel.AddTab(MakePostProcessTab(m_inspected));
  m_panel.AddTab(MakeRecognizerTab(m_inspected));
  m_panel.AddTab(MakeShapesTab(m_inspected));
  m_panel.AddTab(MakeBrushesTab(m_inspected));
  m_panel.AddTab(MakeStrokeDataTab(m_inspected));
  m_panel.AddTab(MakeVectorTab(m_inspected));
  m_panel.AddTab(MakeRenderingTab(m_inspected));
  auto performance = std::make_unique<PerformanceTab>(m_inspected, m_view);
  m_performance = performance.get();
  m_panel.AddTab(std::move(performance));
}

void App::ApplyTheme(bool isDark) {
  m_isDark = isDark;
  SetStyle(m_scale, isDark);
  m_screen.SetPaper(isDark ? Folio::ColorRgba{20, 21, 25, 255}
                           : Folio::ColorRgba{255, 255, 255, 255});
}

void App::ProcessEvent(const SDL_Event& event) {
  const double arrivedSec = GetNowSec();
  const Stopwatch watch;
  const bool wasInUse = m_input.IsToolInUse();
  if (event.type == SDL_EVENT_KEY_DOWN)
    ProcessKey(event.key);
  else
    m_input.Process(event, m_panel.GetTool());

  const bool isInUse = m_input.IsToolInUse() && &m_panel.GetTool() == &m_pen;
  if (isInUse && !wasInUse) m_latency.StartStroke();
  if (isInUse && !m_input.IsPenLifted() &&
      (event.type == SDL_EVENT_PEN_MOTION || event.type == SDL_EVENT_MOUSE_MOTION)) {
    m_latency.AddSample(static_cast<double>(event.common.timestamp) * 1e-9, arrivedSec,
                        m_pen.EditSimulatedLatencyMs());
  }
  m_workMs += watch.GetMs();
}

void App::ProcessKey(const SDL_KeyboardEvent& key) {
  if (ImGui::GetIO().WantTextInput) return;  // Typing a number into a slider
  if (!(key.mod & SDL_KMOD_CTRL) || m_input.IsToolInUse()) return;
  if (key.key == SDLK_Z && !(key.mod & SDL_KMOD_SHIFT))
    m_page.Undo();
  else if (key.key == SDLK_Z || key.key == SDLK_Y)
    m_page.Redo();
}

bool App::DrawLiveInk(double nowSec) {
  m_input.EndLiftedStroke(SDL_GetTicksNS());
  const Folio::Brush& brush = m_panel.ShowsInk() ? m_pen.GetLiveBrush() : kNoBrush;
  if (&m_panel.GetTool() != &m_pen || !m_liveInk.CanDraw(brush)) return false;
  m_pen.Continue(nowSec);
  // The pen may have lifted and come down again since the last time
  if (!m_pen.IsShownLive()) FinishLiveInk(nowSec);
  const Folio::Ink* ink = m_pen.MakeLiveInk(nowSec);
  if (!ink) return false;

  const double madeSec = GetNowSec();
  DrawStraight(*ink, nowSec);
  m_latency.LiveInkIsDrawn(madeSec, GetNowSec(), m_refreshMs);
  return true;
}

void App::DrawStraight(const Folio::Ink& ink, double nowSec) {
  m_live.capsules.clear();
  m_live.coatEnds.clear();
  if (m_panel.ShowsInk()) m_live = ink;
  m_screen.StartLiveMarks(m_live);
  m_panel.DrawMarks(m_screen);
  m_screen.FinishLiveMarks();
  m_liveInk.Draw(m_screen, m_live, m_panel.ShowsInk() ? m_pen.GetLiveBrush() : kNoBrush,
                 m_panel.GetPageBox(), nowSec);
}

// What is on the screen now ends with the guess, which was ahead of where the pen lifted. It would
// stay until the next frame, so the finished stroke takes its place at once.
void App::FinishLiveInk(double nowSec) {
  if (!m_liveInk.IsDrawing()) return;
  if (const auto finished = m_pen.GetFinished()) {
    DrawStraight(m_playback.Draw(finished->stroke, nowSec, m_pen.GetSettings()), nowSec);
  }
  m_liveInk.Finish();
}

Pace App::Frame(double nowSec) {
  if (m_panel.IsDark() != m_isDark) ApplyTheme(m_panel.IsDark());
  const bool isTesting = m_performance->Continue();
  const Stopwatch watch;
  const bool isWaiting = m_pen.Continue(nowSec);
  if (!m_pen.IsShownLive()) {
    FinishLiveInk(nowSec);
    if (!m_input.IsToolInUse()) m_liveInk.Prepare();
  }
  ImGui::NewFrame();

  // The ink that changes, and the tool on top of it
  m_screen.SetShowsInk(m_panel.ShowsInk());
  const auto& post = m_pen.GetSettings().postProcessing;
  m_screen.SetCurveSmoothing(post.enableCurveSmoothing, post.curveSmoothingMaxTurnDeg);
  m_screen.Begin(m_view);
  m_playback.SetIsOn(m_panel.PlaysEffects());
  bool isMoving = m_screen.DrawMovingStrokes(m_page, m_playback, nowSec);
  if (isWaiting || m_input.IsToolInUse() || m_input.IsPointerOnPage()) {
    m_panel.GetTool().Draw(m_screen, m_input.GetPointer(), nowSec);
  }
  // Snow lies on top of the ink it landed on
  Folio::Ink snow = m_playback.MoveSnow(m_page, nowSec);
  isMoving |= !snow.capsules.empty();
  m_screen.DrawInk(std::move(snow));
  if (!m_pen.IsShownLive()) m_panel.DrawMarks(m_screen);

  m_panel.Show();
  ImGui::Render();

  m_screen.Render(m_page, m_playback, nowSec);

  m_latency.FrameIsMade(GetNowSec());
  m_performance->AddFrame(m_workMs + watch.GetMs());
  m_workMs = 0.0;
  if (isTesting || isWaiting || m_input.IsToolInUse()) return Pace::Fastest;
  return isMoving ? Pace::Effects : Pace::Still;
}

void App::FrameIsDrawn(uint64_t frameId) { m_latency.FrameIsDrawn(GetNowSec(), frameId); }

}  // namespace Inspector
