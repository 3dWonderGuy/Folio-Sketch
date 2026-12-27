// The window and the main loop. The app itself is in app.hpp.

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <backends/imgui_impl_opengl3.h>
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>

#include <cstdint>

#include "inspector/app.hpp"
#include "inspector/opengl.hpp"

#ifdef __ANDROID__
#include <sys/system_properties.h>

#include <cstdlib>

#include "inspector/android/pen_input.hpp"
#include "inspector/android/screen_times.hpp"
#endif

namespace {

void RunLoop(SDL_Window* window, Inspector::App& app) {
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

    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    pace = app.Frame(static_cast<double>(SDL_GetTicksNS()) * 1e-9);
    if (pace == Inspector::Pace::Fastest)
      framesLeft = kFramesAfterEvent;
    else if (framesLeft > 0)
      --framesLeft;

    int width = 0, height = 0;
    SDL_GetWindowSizeInPixels(window, &width, &height);
    glViewport(0, 0, width, height);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    uint64_t frameId = 0;
#ifdef __ANDROID__
    app.GetLatency().FindShownFrames([&](uint64_t id) { return screenTimes.GetShownSec(id); });
    frameId = screenTimes.GetNextFrameId();
#endif
    liveInk.BeforeSwap();
    SDL_GL_SwapWindow(window);
    if (app.IsWriting() && !isLive) glFinish();  // To know when the ink is really drawn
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
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
#ifdef __ANDROID__
  constexpr const char* kShaderVersion = "#version 300 es";
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#else
  constexpr const char* kShaderVersion = "#version 330 core";
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
#endif
  SDL_WindowFlags flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
#ifdef __ANDROID__
  flags |= SDL_WINDOW_FULLSCREEN;
#endif
  SDL_Window* window = SDL_CreateWindow("Folio Inspector", 1400, 900, flags);
  SDL_GLContext context = window ? SDL_GL_CreateContext(window) : nullptr;
  if (!context) {
    SDL_Log("Could not open a window: %s", SDL_GetError());
    SDL_Quit();
    return 1;
  }
  SDL_GL_SetSwapInterval(1);

  // Window sizes are in the system's own units, which may already include part of the scaling
  const float scale = SDL_GetWindowDisplayScale(window) / SDL_GetWindowPixelDensity(window);

  ImGui::CreateContext();
  ImGui::GetIO().IniFilename = nullptr;  // Do not leave a settings file behind
  ImGui::GetIO().Fonts->AddFontDefaultVector();
  ImGui_ImplSDL3_InitForOpenGL(window, context);
  ImGui_ImplOpenGL3_Init(kShaderVersion);
#ifdef __ANDROID__
  Inspector::StartPenInput(window);
#endif

  {
    Inspector::App app(window, scale, GetPixelsPerMm(scale));
    RunLoop(window, app);
  }

  ImGui_ImplOpenGL3_Shutdown();
  ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  SDL_GL_DestroyContext(context);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
