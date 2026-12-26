// Speed and memory: latency, the time for each frame, a speed test of the library, and buttons that
// fill the page to see when it gets slow.

#ifndef FOLIO_INSPECTOR_PERFORMANCE_TAB_HPP_
#define FOLIO_INSPECTOR_PERFORMANCE_TAB_HPP_

#include <array>
#include <cstddef>

#include "inspector/tabs/speed_test.hpp"
#include "inspector/tabs/tab.hpp"
#include "inspector/view.hpp"

namespace Inspector {

class PerformanceTab : public Tab {
 private:
  static constexpr int kFrames = 120;

  Inspected& m_inspected;  // The tests use the brush and settings of the pen
  const View& m_view;

  std::array<float, kFrames> m_frameMs{};  // The latest frames, in a circle
  int m_nextFrame = 0;

  // Looked up twice a second
  double m_memoryTimeSec = -1.0;
  double m_appMb = 0.0;
  double m_inkMb = 0.0;

  SpeedTest m_speedTest;

  void ShowLive();
  void ShowStressTest();
  void ShowSpeedTest();

 public:
  PerformanceTab(Inspected& inspected, const View& view) : m_inspected(inspected), m_view(view) {}

  // How long the app worked for a frame, with the pen input before it
  void AddFrame(double ms);

  // Goes on with the speed test if it was started. Returns true while there is more to do.
  bool Continue();

  [[nodiscard]] const char* GetName() const override { return "Performance"; }
  void ShowSettings() override;
  void ShowData() override;
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_PERFORMANCE_TAB_HPP_
