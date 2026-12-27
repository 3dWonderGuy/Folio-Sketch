#include "inspector/android/pen_input.hpp"

#include <jni.h>

#include <atomic>

#include "inspector/android/clock.hpp"

namespace Inspector {
namespace {

// The same numbers as in InspectorActivity.java
enum class Action { Down = 0, Move = 1, Up = 2 };

constexpr SDL_PenID kPen = 1;

// Set by the app, read by the Android thread that reports the pen
std::atomic<SDL_WindowID> window_id{0};

Uint64 GetEventTime(jlong androidNs) {
  const Sint64 time = ToSdlTime(androidNs);
  return time > 0 ? static_cast<Uint64>(time) : 1;  // 0 would mean "now"
}

struct Sender {
  SDL_WindowID window;
  Uint64 timeNs;
  float x, y;

  void Axis(SDL_PenAxis axis, float value) const {
    SDL_Event event{};
    event.paxis.type = SDL_EVENT_PEN_AXIS;
    event.paxis.timestamp = timeNs;
    event.paxis.windowID = window;
    event.paxis.which = kPen;
    event.paxis.x = x;
    event.paxis.y = y;
    event.paxis.axis = axis;
    event.paxis.value = value;
    SDL_PushEvent(&event);
  }

  void Motion() const {
    SDL_Event event{};
    event.pmotion.type = SDL_EVENT_PEN_MOTION;
    event.pmotion.timestamp = timeNs;
    event.pmotion.windowID = window;
    event.pmotion.which = kPen;
    event.pmotion.x = x;
    event.pmotion.y = y;
    SDL_PushEvent(&event);
  }

  void Touch(bool isDown) const {
    SDL_Event event{};
    event.ptouch.type = isDown ? SDL_EVENT_PEN_DOWN : SDL_EVENT_PEN_UP;
    event.ptouch.timestamp = timeNs;
    event.ptouch.windowID = window;
    event.ptouch.which = kPen;
    event.ptouch.x = x;
    event.ptouch.y = y;
    event.ptouch.down = isDown;
    SDL_PushEvent(&event);
  }

  // The panel only knows a mouse, so the pen also acts as one. The page ignores this mouse.
  void MouseMotion() const {
    SDL_Event event{};
    event.motion.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.timestamp = timeNs;
    event.motion.windowID = window;
    event.motion.which = SDL_PEN_MOUSEID;
    event.motion.x = x;
    event.motion.y = y;
    SDL_PushEvent(&event);
  }

  void MouseButton(bool isDown) const {
    SDL_Event event{};
    event.button.type = isDown ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    event.button.timestamp = timeNs;
    event.button.windowID = window;
    event.button.which = SDL_PEN_MOUSEID;
    event.button.button = SDL_BUTTON_LEFT;
    event.button.down = isDown;
    event.button.clicks = 1;
    event.button.x = x;
    event.button.y = y;
    SDL_PushEvent(&event);
  }
};

}  // namespace

void StartPenInput(SDL_Window* window) { window_id = SDL_GetWindowID(window); }

}  // namespace Inspector

// One sample. Tilt is in degrees from upright, as in SDL.
extern "C" JNIEXPORT void JNICALL Java_org_foliosketch_inspector_InspectorActivity_onPenSample(
    JNIEnv*, jclass, jint action, jfloat x, jfloat y, jfloat pressure, jfloat tiltX, jfloat tiltY,
    jlong timeNs) {
  using namespace Inspector;
  const SDL_WindowID window = window_id;
  if (window == 0) return;
  const Sender send{window, GetEventTime(timeNs), x, y};

  // Before the place, which is what makes the app use them
  send.Axis(SDL_PEN_AXIS_PRESSURE, pressure);
  send.Axis(SDL_PEN_AXIS_XTILT, tiltX);
  send.Axis(SDL_PEN_AXIS_YTILT, tiltY);

  send.MouseMotion();
  switch (static_cast<Action>(action)) {
    case Action::Down:
      send.Touch(true);
      send.MouseButton(true);
      break;
    case Action::Move:
      send.Motion();
      break;
    case Action::Up:
      send.Touch(false);
      send.MouseButton(false);
      break;
  }
}
