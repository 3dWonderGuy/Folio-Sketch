// Messages from the backends: which graphics chip is used, how much memory a layer takes, and what
// went wrong. Only for things that happen now and then, never for every frame.
//
// By default they go to the terminal, and on Android to logcat with the tag "Folio". To show them
// in your app instead, or to silence them:
//
//   Folio::Backends::SetLogFunction([](LogLevel level, const char* message) { ... });

#ifndef FOLIO_BACKENDS_COMMON_LOG_HPP_
#define FOLIO_BACKENDS_COMMON_LOG_HPP_

namespace Folio::Backends {

enum class LogLevel {
  Info,     // Good to know
  Warning,  // Ink is still drawn, but something is not as it should be
  Error     // Something cannot be drawn
};

// `message` is only valid during the call. It may be called from any thread that draws.
using LogFunction = void (*)(LogLevel level, const char* message);

// Null goes back to the default
void SetLogFunction(LogFunction function) noexcept;

// Used by the backends. `part` is the one that speaks, such as "Ink"; the rest is as in printf.
#if defined(__GNUC__) || defined(__clang__)
__attribute__((format(printf, 3, 4)))
#endif
void Log(LogLevel level, const char* part, const char* format, ...) noexcept;

}  // namespace Folio::Backends

#endif  // FOLIO_BACKENDS_COMMON_LOG_HPP_
