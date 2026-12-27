// What the tabs show about the stroke being written, or the last one: values and graphs. Each tab
// picks the few that belong to its subject.

#ifndef FOLIO_INSPECTOR_LIVE_DATA_HPP_
#define FOLIO_INSPECTOR_LIVE_DATA_HPP_

#include <imgui.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "inspector/input_settings.hpp"
#include "inspector/latency.hpp"
#include "inspector/page.hpp"
#include "inspector/playback.hpp"
#include "inspector/recording.hpp"
#include "inspector/tools/pen_tool.hpp"

namespace Inspector {

class Screen;

// Everything a tab can look at
struct Inspected {
  Page& page;
  PenTool& pen;
  const Recording& recording;
  const Latency& latency;
  Playback& playback;
  InputSettings& input;
  Screen& screen;

  // The moment pointed at in a graph, seconds since pen down. Below 0 if there is none.
  double pointedSec = -1.0;

  [[nodiscard]] double GetStartSec() const { return recording.samples.front().timestampSec; }

  // On the clock of the samples: the moment pointed at, or else the latest
  [[nodiscard]] double GetMomentSec() const {
    return pointedSec >= 0.0 ? GetStartSec() + pointedSec : recording.samples.back().timestampSec;
  }

  // False after its stroke was erased or undone
  [[nodiscard]] bool IsOnPage() const;
};

// The same thing has the same color in the graphs and on the page
inline constexpr Folio::ColorRgba kSampleColor{255, 90, 90, 255};     // What the pen sent
inline constexpr Folio::ColorRgba kSmoothedColor{240, 180, 20, 255};  // The line while writing
inline constexpr Folio::ColorRgba kGuessColor{0, 200, 230, 255};      // Ahead of the pen
inline constexpr Folio::ColorRgba kKeptColor{60, 210, 110, 255};      // After the clean-up
inline constexpr Folio::ColorRgba kWidthColor{170, 130, 255, 255};

inline constexpr float kToDegrees = 57.29578f;

[[nodiscard]] double Distance(const Folio::Point2D& a, const Folio::Point2D& b);
[[nodiscard]] float GetTiltDeg(const Folio::StylusInputPoint& p);
[[nodiscard]] double GetLengthMm(const Recording& recording);

// The first point at or after a moment. `points` must not be empty.
template <typename Point>
const Point& FindAt(const std::vector<Point>& points, double timeSec) {
  const auto found =
      std::lower_bound(points.begin(), points.end(), timeSec,
                       [](const Point& p, double time) { return p.timestampSec < time; });
  return found == points.end() ? points.back() : *found;
}

// -------------------------------------------------------------------------------------------------
// Values
// -------------------------------------------------------------------------------------------------

// Names with their values. Exists as long as it is being filled; the widths are in letters.
//
//   ValueTable table(9, 10);
//   table.Row("Speed", "%.0f mm/s", speed);
class ValueTable {
 private:
  bool m_isOpen;

 public:
  ValueTable(float nameWidth, float valueWidth);
  ~ValueTable();
  ValueTable(const ValueTable&) = delete;
  ValueTable& operator=(const ValueTable&) = delete;

  template <typename... Values>
  void Row(const char* name, const char* format, Values... values) {
    if (!m_isOpen) return;
    ImGui::TableNextColumn();
    ImGui::TextDisabled("%s", name);
    ImGui::TableNextColumn();
    ImGui::Text(format, values...);
  }
};

// -------------------------------------------------------------------------------------------------
// Graphs
// -------------------------------------------------------------------------------------------------

struct Graph {
  struct Line {
    Folio::ColorRgba color;
    std::vector<ImVec2> points;  // x is seconds since pen down, y is the value
  };

  const char* title;
  const char* format;  // For the highest value
  float least;         // The top of the graph is at least this
  std::vector<Line> lines;
};

[[nodiscard]] Graph MakePressureGraph(const Inspected& inspected);
[[nodiscard]] Graph MakeSpeedGraph(const Inspected& inspected);
[[nodiscard]] Graph MakeWidthGraph(const Inspected& inspected);
[[nodiscard]] Graph MakeTiltGraph(const Inspected& inspected);
[[nodiscard]] Graph MakeBehindGraph(const Inspected& inspected);  // How far the ink trails the pen
[[nodiscard]] Graph MakeSampleGapGraph(const Inspected& inspected);
[[nodiscard]] Graph MakeLatencyGraph(const Inspected& inspected);

// Side by side in the room that is left, and notices where the pointer is
void ShowGraphs(Inspected& inspected, const std::vector<Graph>& graphs);

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_LIVE_DATA_HPP_
