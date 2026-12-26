// The pen on Android. SDL reports it too, but without the time of each sample, and the library
// needs that to work out the speed. So InspectorActivity.java reads the pen itself, and this passes
// its samples on as the same SDL events that a pen gives on other systems.

#ifndef FOLIO_INSPECTOR_ANDROID_PEN_INPUT_HPP_
#define FOLIO_INSPECTOR_ANDROID_PEN_INPUT_HPP_

#include <SDL3/SDL.h>

namespace Inspector {

// Samples before this are dropped. The window gets the events.
void StartPenInput(SDL_Window* window);

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_ANDROID_PEN_INPUT_HPP_
