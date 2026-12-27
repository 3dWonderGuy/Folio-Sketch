#include "folio_backends/common/log.hpp"

#include <atomic>
#include <cstdarg>
#include <cstdio>

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace Folio::Backends {
namespace {

void WriteToDefault(LogLevel level, const char* message) {
#ifdef __ANDROID__
  const int priority = level == LogLevel::Error     ? ANDROID_LOG_ERROR
                       : level == LogLevel::Warning ? ANDROID_LOG_WARN
                                                    : ANDROID_LOG_INFO;
  __android_log_write(priority, "Folio", message);
#else
  const char* name = level == LogLevel::Error     ? "error"
                     : level == LogLevel::Warning ? "warning"
                                                  : "info";
  std::fprintf(stderr, "[Folio %s] %s\n", name, message);
#endif
}

std::atomic<LogFunction> g_function{&WriteToDefault};

}  // namespace

void SetLogFunction(LogFunction function) noexcept {
  g_function = function ? function : &WriteToDefault;
}

void Log(LogLevel level, const char* part, const char* format, ...) noexcept {
  char message[1024];  // Longer ones are cut off
  const int used = std::snprintf(message, sizeof(message), "%s: ", part);
  if (used < 0 || used >= static_cast<int>(sizeof(message))) return;
  std::va_list values;
  va_start(values, format);
  std::vsnprintf(message + used, sizeof(message) - static_cast<size_t>(used), format, values);
  va_end(values);
  g_function.load()(level, message);
}

}  // namespace Folio::Backends
