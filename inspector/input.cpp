#include "inspector/input.hpp"

#include <cmath>
#include <iterator>

namespace Inspector {

Folio::StylusInputPoint Input::MakeSample(Uint64 timeNs) const {
  const Folio::Point2D place = m_view.ToPage(m_x, m_y);
  Folio::StylusInputPoint sample;
  sample.x = place.x;
  sample.y = place.y;
  sample.timestampSec = static_cast<double>(timeNs) * 1e-9;
  sample.pressure = -1.0f;  // A mouse has none
  if (m_using == Device::Pen) {
    sample.pressure = m_pressure;
    sample.tiltX = m_tiltX;
    sample.tiltY = m_tiltY;
  }
  return sample;
}

void Input::Start(Device device, Tool& tool, Uint64 timeNs) {
  if (m_using != Device::None || m_panel.Covers(m_x, m_y)) return;
  m_using = device;
  m_tool = &tool;
  m_fingers.clear();  // The palm that came down first
  m_writingPressure = m_pressure;
  m_tool->Down(MakeSample(timeNs), m_view.zoom);
}

void Input::Continue(Device device, Uint64 timeNs) {
  if (m_using != device) return;
  m_writingPressure = m_pressure;
  m_tool->Move(MakeSample(timeNs));
}

void Input::Finish(Device device) {
  if (m_using != device) return;
  m_using = Device::None;
  m_isLifted = false;
  m_tool->Up();
}

bool Input::IsLiftedTooLong(Uint64 timeNs) const {
  const double limitNs = m_settings.joinLiftsMs * 1e6;
  return timeNs > m_liftedNs && static_cast<double>(timeNs - m_liftedNs) > limitNs;
}

void Input::EndLiftedStroke(Uint64 nowNs) {
  if (m_isLifted && IsLiftedTooLong(nowNs)) Finish(Device::Pen);
}

// The pen reports its place above the glass too, so the gap gets the path it really took
void Input::GoOnAfterLift(Uint64 timeNs) {
  m_isLifted = false;
  m_tool->Return();
  for (const Folio::StylusInputPoint& sample : m_whileLifted) m_tool->Move(sample);
  Continue(Device::Pen, timeNs);
}

void Input::Cancel() {
  m_isPanning = false;
  m_fingers.clear();
  if (m_isLifted) Finish(Device::Pen);  // This stroke was complete
  if (m_using == Device::None) return;
  m_using = Device::None;
  m_tool->Cancel();
}

void Input::Process(const SDL_Event& event, Tool& tool) {
  switch (event.type) {
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    case SDL_EVENT_MOUSE_WHEEL:
      ProcessMouse(event, tool);
      break;

    case SDL_EVENT_PEN_AXIS:
    case SDL_EVENT_PEN_MOTION:
    case SDL_EVENT_PEN_DOWN:
    case SDL_EVENT_PEN_UP:
      ProcessPen(event, tool);
      break;

    case SDL_EVENT_FINGER_DOWN:
    case SDL_EVENT_FINGER_MOTION:
    case SDL_EVENT_FINGER_UP:
    case SDL_EVENT_FINGER_CANCELED:
      ProcessFinger(event);
      break;

    case SDL_EVENT_WINDOW_FOCUS_LOST:
      Cancel();
      break;

    default:
      break;
  }
}

void Input::ProcessMouse(const SDL_Event& event, Tool& tool) {
  // SDL also reports pens and fingers as a mouse, for programs that only know mice
  const auto isRealMouse = [](SDL_MouseID which) {
    return which != SDL_PEN_MOUSEID && which != SDL_TOUCH_MOUSEID;
  };

  if (event.type == SDL_EVENT_MOUSE_WHEEL) {
    if (m_using != Device::None || m_panel.Covers(event.wheel.mouse_x, event.wheel.mouse_y)) return;
    if (SDL_GetModState() & SDL_KMOD_SHIFT) {
      m_view.Pan(-event.wheel.x * 40.0, event.wheel.y * 40.0);
    } else {
      m_view.ZoomAt(event.wheel.mouse_x, event.wheel.mouse_y, std::pow(1.15, event.wheel.y));
    }
    return;
  }

  if (event.type == SDL_EVENT_MOUSE_MOTION) {
    if (!isRealMouse(event.motion.which)) return;
    m_x = event.motion.x;
    m_y = event.motion.y;
    if (m_isPanning) m_view.Pan(event.motion.xrel, event.motion.yrel);
    Continue(Device::Mouse, event.motion.timestamp);
    return;
  }

  if (!isRealMouse(event.button.which)) return;
  m_x = event.button.x;
  m_y = event.button.y;
  const bool isLeft = event.button.button == SDL_BUTTON_LEFT;
  if (!isLeft && event.button.button != SDL_BUTTON_MIDDLE) return;

  if (event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
    m_isPanning = false;
    if (isLeft) Finish(Device::Mouse);
  } else if (!isLeft || (SDL_GetModState() & SDL_KMOD_SHIFT)) {
    m_isPanning = m_using == Device::None && !m_panel.Covers(m_x, m_y);
  } else if (!m_isPanning) {
    Start(Device::Mouse, tool, event.button.timestamp);
  }
}

void Input::ProcessPen(const SDL_Event& event, Tool& tool) {
  constexpr float kToRadians = 3.14159265f / 180.0f;
  switch (event.type) {
    case SDL_EVENT_PEN_AXIS:
      if (event.paxis.axis == SDL_PEN_AXIS_PRESSURE) m_pressure = event.paxis.value;
      if (event.paxis.axis == SDL_PEN_AXIS_XTILT) m_tiltX = event.paxis.value * kToRadians;
      if (event.paxis.axis == SDL_PEN_AXIS_YTILT) m_tiltY = event.paxis.value * kToRadians;
      break;

    case SDL_EVENT_PEN_MOTION:
      m_x = event.pmotion.x;
      m_y = event.pmotion.y;
      if (m_isLifted) {
        m_whileLifted.push_back(MakeSample(event.pmotion.timestamp));
        // It has none above the glass, but the line should not get thin there
        m_whileLifted.back().pressure = m_liftedPressure;
        break;
      }
      Continue(Device::Pen, event.pmotion.timestamp);
      break;

    case SDL_EVENT_PEN_DOWN:
      m_x = event.ptouch.x;
      m_y = event.ptouch.y;
      if (m_isLifted && !IsLiftedTooLong(event.ptouch.timestamp) && !m_panel.Covers(m_x, m_y)) {
        GoOnAfterLift(event.ptouch.timestamp);
        break;
      }
      if (m_isLifted) Finish(Device::Pen);
      Start(Device::Pen, tool, event.ptouch.timestamp);
      break;

    default:  // Pen up
      if (m_using != Device::Pen) break;
      if (m_settings.joinLiftsMs <= 0.0f) {
        Finish(Device::Pen);
        break;
      }
      m_isLifted = true;
      m_liftedNs = event.ptouch.timestamp;
      m_liftedPressure = m_writingPressure;
      m_whileLifted.clear();
      m_tool->Lift();
      break;
  }
}

void Input::ProcessFinger(const SDL_Event& event) {
  const SDL_TouchFingerEvent& touch = event.tfinger;
  if (touch.touchID == SDL_PEN_TOUCHID || touch.touchID == SDL_MOUSE_TOUCHID) return;
  if (m_using != Device::None) return;

  // SDL gives places as a part of the window, from 0 to 1
  int width = 0, height = 0;
  SDL_GetWindowSize(SDL_GetWindowFromID(touch.windowID), &width, &height);
  const Finger place{touch.x * static_cast<float>(width), touch.y * static_cast<float>(height)};

  if (event.type == SDL_EVENT_FINGER_DOWN) {
    if (!m_panel.Covers(place.x, place.y)) m_fingers[touch.fingerID] = place;
    return;
  }
  const auto moved = m_fingers.find(touch.fingerID);
  if (moved == m_fingers.end()) return;
  if (event.type != SDL_EVENT_FINGER_MOTION) {
    m_fingers.erase(moved);
    return;
  }

  if (m_fingers.size() != 2) {
    moved->second = place;
    return;
  }
  // How the middle between the fingers, and the distance between them, changed
  const Finger& other =
      moved == m_fingers.begin() ? std::next(moved)->second : m_fingers.begin()->second;
  const Finger before = moved->second;
  const double distanceBefore = std::hypot(before.x - other.x, before.y - other.y);
  const double distance = std::hypot(place.x - other.x, place.y - other.y);
  m_view.Pan((place.x - before.x) / 2.0, (place.y - before.y) / 2.0);
  if (distanceBefore > 1.0 && distance > 1.0) {
    m_view.ZoomAt((place.x + other.x) / 2.0, (place.y + other.y) / 2.0, distance / distanceBefore);
  }
  moved->second = place;
}

}  // namespace Inspector
