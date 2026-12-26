// Measures how fast the library is with pretend handwriting, one step at a time so that the window
// keeps answering.

#ifndef FOLIO_INSPECTOR_SPEED_TEST_HPP_
#define FOLIO_INSPECTOR_SPEED_TEST_HPP_

#include <cstddef>
#include <vector>

#include "folio_sketch.hpp"

namespace Inspector {

// Half-second strokes laid out in lines like a written page, the first at `corner`
[[nodiscard]] std::vector<Folio::Stroke> MakeHandwriting(size_t count, Folio::Point2D corner,
                                                         const Folio::Brush& brush,
                                                         const Folio::InkingConfig& settings);

// How much memory the stroke takes, in bytes
[[nodiscard]] size_t GetMemoryUse(const Folio::Stroke& stroke);

class SpeedTest {
 public:
  struct Result {
    const char* name;
    double value;
    const char* format;  // How to print the value, with its unit
    double limit;        // Above this it would be felt while writing. 0 if there is no such limit.
  };

 private:
  static constexpr int kSteps = 4;

  int m_step = kSteps;  // The next one. kSteps means that nothing is left to do.
  Folio::Brush m_brush;
  Folio::InkingConfig m_settings;
  std::vector<Result> m_results;

  void MeasureWriting(double strokeSec, int times, const char* frameName, const char* upName);
  void MeasurePage();

 public:
  // Tests with this brush and these settings, to see what they cost
  void Start(const Folio::Brush& brush, const Folio::InkingConfig& settings);

  // Does the next step, if there is one. Each takes less than about half a second.
  void Continue();

  [[nodiscard]] bool IsRunning() const { return m_step < kSteps; }
  [[nodiscard]] const std::vector<Result>& GetResults() const { return m_results; }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_SPEED_TEST_HPP_
