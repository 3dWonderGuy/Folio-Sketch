// The window and the main loop. The app itself is in app.hpp.

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>

#include <cstdint>
#include <string>

#include "inspector/app.hpp"
#include "inspector/painter.hpp"

#ifdef __ANDROID__
#include <sys/system_properties.h>

#include <cstdlib>

#include "inspector/android/pen_input.hpp"
#include "inspector/android/screen_times.hpp"
#endif

namespace {

void RunLoop(Inspector::Painter& painter, Inspector::App& app) {
  // After the last event a few more frames are shown, because the UI reacts one frame later
  constexpr int kFramesAfterEvent = 3;
  // For effects that play by themselves. More would only cost battery and heat.
  constexpr Sint32 kEffectsFrameMs = 1000 / 60;
  int framesLeft = kFramesAfterEvent;
  Inspector::Pace pace = Inspector::Pace::Still;
  Uint64 frameStartMs = 0;
  // While the ink goes straight to the screen, frames are only for the panel
  constexpr Sint32 kPanelFrameMs = 1000 / 30;
  constexpr Sint32 kSoonMs = 4;
  bool isLive = false;
  Inspector::LiveInk& liveInk = app.GetLiveInk();
#ifdef __ANDROID__
  Inspector::ScreenTimes screenTimes;
#endif

  while (true) {
    // Sleep until something happens, or until the next frame of an effect
    SDL_Event event;
    bool hasEvent = false;
    if (isLive) {
      hasEvent = SDL_WaitEventTimeout(&event, kSoonMs);
    } else if (framesLeft > 0) {
      hasEvent = SDL_PollEvent(&event);
    } else if (pace == Inspector::Pace::Still && liveInk.IsShown()) {
      hasEvent = SDL_WaitEventTimeout(&event, 500);
    } else if (pace == Inspector::Pace::Effects) {
      const auto passedMs = static_cast<Sint32>(SDL_GetTicks() - frameStartMs);
      hasEvent = SDL_WaitEventTimeout(&event, SDL_max(0, kEffectsFrameMs - passedMs));
    } else {
      hasEvent = SDL_WaitEvent(&event);
    }
    while (hasEvent) {
      if (event.type == SDL_EVENT_QUIT) return;
      ImGui_ImplSDL3_ProcessEvent(&event);
      app.ProcessEvent(event);
      framesLeft = kFramesAfterEvent;
      hasEvent = SDL_PollEvent(&event);
    }

    const double nowSec = static_cast<double>(SDL_GetTicksNS()) * 1e-9;
    liveInk.RestIfUnused(nowSec);
    isLive = app.DrawLiveInk(nowSec);
    if (isLive && SDL_GetTicks() - frameStartMs < kPanelFrameMs) continue;
    frameStartMs = SDL_GetTicks();

    painter.StartFrame();
    pace = app.Frame(static_cast<double>(SDL_GetTicksNS()) * 1e-9);
    if (pace == Inspector::Pace::Fastest)
      framesLeft = kFramesAfterEvent;
    else if (framesLeft > 0)
      --framesLeft;

    painter.DrawWindow();

    uint64_t frameId = 0;
#ifdef __ANDROID__
    app.GetLatency().FindShownFrames([&](uint64_t id) { return screenTimes.GetShownSec(id); });
    frameId = screenTimes.GetNextFrameId();
#endif
    liveInk.BeforeSwap();
    painter.ShowWindow();
    if (app.IsWriting() && !isLive) painter.WaitUntilDrawn();  // For the latency
    app.FrameIsDrawn(frameId);
  }
}

// How many pixels a millimeter is at 100%, by what the system says about the screen
double GetPixelsPerMm(float scale) {
#ifdef __ANDROID__
  // Not from `scale`: that also follows the display size chosen in the tablet's settings
  char text[PROP_VALUE_MAX] = {};
  const int pixelsPerInch =
      __system_property_get("ro.sf.lcd_density", text) > 0 ? std::atoi(text) : 0;
  if (pixelsPerInch > 0) return pixelsPerInch / 25.4;
#endif
  return scale * 96.0 / 25.4;  // 96 pixels to the inch is a scale of 1
}

// Runs the app in this window until it is closed. Returns false if the graphics chip cannot be
// used.
bool Run(SDL_Window* window) {
  Inspector::Painter painter;
  if (!painter.Start(window)) return false;
#ifdef __ANDROID__
  Inspector::StartPenInput(window);
#endif
  // Window sizes are in the system's own units, which may already include part of the scaling
  const float scale = SDL_GetWindowDisplayScale(window) / SDL_GetWindowPixelDensity(window);
  Inspector::App app(window, painter, scale, GetPixelsPerMm(scale));
  RunLoop(painter, app);
  return true;
}

}  // namespace

int main(int, char**) {
  SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");  // Of a tablet
  // SDL puts a marker among the events whenever it looks for new ones. On Android that marker wakes
  // SDL up again, so waiting would keep a processor core busy and the tablet hot.
  SDL_SetHint(SDL_HINT_POLL_SENTINEL, "0");
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    SDL_Log("Could not start SDL: %s", SDL_GetError());
    return 1;
  }
  SDL_WindowFlags flags = Inspector::Painter::PrepareWindow() | SDL_WINDOW_RESIZABLE |
                          SDL_WINDOW_HIGH_PIXEL_DENSITY;
#ifdef __ANDROID__
  flags |= SDL_WINDOW_FULLSCREEN;
#endif
  SDL_Window* window = SDL_CreateWindow("Folio Inspector", 1400, 900, flags);
  if (!window) {
    SDL_Log("Could not open a window: %s", SDL_GetError());
    SDL_Quit();
    return 1;
  }

  ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;  // Do not leave a settings file behind
  ImGui::GetIO().Fonts->AddFontDefaultVector();
  const bool isShown = Run(window);
  if (!isShown) {
    // Someone who starts it by its icon has no terminal to read
    const std::string reason = SDL_GetError();
    SDL_Log("The graphics chip cannot be used: %s", reason.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "The graphics chip cannot be used",
                             reason.c_str(), window);
  }
  ImGui::DestroyContext();
  SDL_DestroyWindow(window);
  SDL_Quit();
  return isShown ? 0 : 1;
}
