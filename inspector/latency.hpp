// How long it takes from the pen to the screen, and where that time goes:
//
//   pen sample --toApp--> the app gets it --work--> the frame is made --drawing--> it is drawn
//     --waiting--> it is on the screen
//
// Measured the same way whatever does the drawing, so that renderers can be compared. The waiting
// is known only if the system tells when a frame was shown, as Android does. What the pen needs
// before its sample gets a time, and the screen to light up, no program can see; only a fast camera
// shows that.

#ifndef FOLIO_INSPECTOR_LATENCY_HPP_
#define FOLIO_INSPECTOR_LATENCY_HPP_

#include <algorithm>
#include <cstdint>
#include <vector>

namespace Inspector {

class Latency {
 public:
  struct Frame {
    double sampleSec;  // When the pen took the sample
    double toAppMs;
    double workMs;
    double drawingMs;
    double waitingMs;  // 0 if it is not known

    [[nodiscard]] double GetTotalMs() const { return toAppMs + workMs + drawingMs + waitingMs; }
  };

 private:
  // Drawn, but not on the screen yet
  struct WaitingFrame {
    uint64_t id;
    double drawnSec;
    Frame frame;
  };

  std::vector<Frame> m_frames;  // Of the last stroke, only those with a new sample
  std::vector<WaitingFrame> m_waiting;
  bool m_knowsWaiting = false;
  bool m_isLive = false;
  double m_sampleSec = 0.0;
  double m_arrivedSec = 0.0;
  double m_simulatedMs = 0.0;
  double m_madeSec = 0.0;
  bool m_hasNewSample = false;
  bool m_isMade = false;

 public:
  // All times are in seconds on the clock of the pen samples. Call these in order.
  void StartStroke() {
    m_frames.clear();
    m_waiting.clear();
    m_hasNewSample = m_isMade = m_isLive = false;
  }
  // `simulatedMs` is held back on purpose. It counts as time on the way to the app.
  void AddSample(double sampleSec, double nowSec, double simulatedMs) {
    m_sampleSec = sampleSec;
    m_arrivedSec = nowSec;
    m_simulatedMs = simulatedMs;
    m_hasNewSample = true;
  }
  void FrameIsMade(double nowSec) {
    m_madeSec = nowSec;
    m_isMade = m_hasNewSample;
    m_hasNewSample = false;
  }
  // `frameId` is the system's number of the frame, or 0 if it does not tell when it is shown
  void FrameIsDrawn(double nowSec, uint64_t frameId) {
    if (!m_isMade) return;
    if (m_isLive) return;  // Only the last frame of a live stroke, after the pen lifted
    m_knowsWaiting = frameId != 0;
    m_isMade = false;
    const Frame frame{m_sampleSec, (m_arrivedSec - m_sampleSec) * 1000.0 + m_simulatedMs,
                      (m_madeSec - m_arrivedSec) * 1000.0, (nowSec - m_madeSec) * 1000.0, 0.0};
    if (m_knowsWaiting)
      m_waiting.push_back({frameId, nowSec, frame});
    else
      m_frames.push_back(frame);
  }

  // Instead of the two above, for ink that goes straight to the screen without a frame. The screen
  // passes every spot once in `refreshMs`, so on average the ink waits half of that.
  void LiveInkIsDrawn(double madeSec, double drawnSec, double refreshMs) {
    if (!m_hasNewSample) return;
    m_hasNewSample = false;
    m_knowsWaiting = m_isLive = true;
    m_frames.push_back({m_sampleSec, (m_arrivedSec - m_sampleSec) * 1000.0 + m_simulatedMs,
                        (madeSec - m_arrivedSec) * 1000.0, (drawnSec - madeSec) * 1000.0,
                        refreshMs * 0.5});
  }

  // Counts the frames that are on the screen by now. `getShownSec` gives the time for the number of
  // a frame: 0 if it is not shown yet, negative if that will never be known.
  template <typename GetShownSec>
  void FindShownFrames(const GetShownSec& getShownSec) {
    std::erase_if(m_waiting, [&](WaitingFrame& waiting) {
      const double shownSec = getShownSec(waiting.id);
      if (shownSec > 0.0) {
        waiting.frame.waitingMs = (shownSec - waiting.drawnSec) * 1000.0;
        m_frames.push_back(waiting.frame);
      }
      return shownSec != 0.0;
    });
  }

  // If not, the numbers end when the frame is drawn
  [[nodiscard]] bool KnowsWaiting() const { return m_knowsWaiting; }

  // If so, the waiting is not measured but the average, see LiveInkIsDrawn
  [[nodiscard]] bool IsLive() const { return m_isLive; }

  [[nodiscard]] const std::vector<Frame>& GetFrames() const { return m_frames; }

  // All zero if there are no frames
  [[nodiscard]] Frame GetAverage() const {
    Frame sum{};
    for (const Frame& f : m_frames) {
      sum.toAppMs += f.toAppMs;
      sum.workMs += f.workMs;
      sum.drawingMs += f.drawingMs;
      sum.waitingMs += f.waitingMs;
    }
    const double count = std::max<double>(1.0, static_cast<double>(m_frames.size()));
    return {0.0, sum.toAppMs / count, sum.workMs / count, sum.drawingMs / count,
            sum.waitingMs / count};
  }
  [[nodiscard]] double GetWorstMs() const {
    double worst = 0.0;
    for (const Frame& f : m_frames) worst = std::max(worst, f.GetTotalMs());
    return worst;
  }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_LATENCY_HPP_
