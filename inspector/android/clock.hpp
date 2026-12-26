// Android counts time from when the device started, SDL from when the app did.

#ifndef FOLIO_INSPECTOR_ANDROID_CLOCK_HPP_
#define FOLIO_INSPECTOR_ANDROID_CLOCK_HPP_

#include <SDL3/SDL.h>
#include <time.h>

namespace Inspector {

// Turns a time of Android, in nanoseconds, into one on SDL's clock
inline Sint64 ToSdlTime(Sint64 androidNs) {
  timespec now{};
  clock_gettime(CLOCK_MONOTONIC, &now);
  const Sint64 ageNs = static_cast<Sint64>(now.tv_sec) * 1000000000 + now.tv_nsec - androidNs;
  return static_cast<Sint64>(SDL_GetTicksNS()) - ageNs;
}

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_ANDROID_CLOCK_HPP_
