#ifndef FOLIO_INSPECTOR_STOPWATCH_HPP_
#define FOLIO_INSPECTOR_STOPWATCH_HPP_

#include <chrono>

namespace Inspector {

// Runs from the moment it is made
class Stopwatch {
 private:
  using Clock = std::chrono::steady_clock;
  Clock::time_point m_start = Clock::now();

 public:
  [[nodiscard]] double GetMs() const {
    return std::chrono::duration<double, std::milli>(Clock::now() - m_start).count();
  }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_STOPWATCH_HPP_
