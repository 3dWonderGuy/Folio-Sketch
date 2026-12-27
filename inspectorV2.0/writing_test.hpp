// Records real handwriting and works out what it asks of the library: how long strokes are, how
// many there are per second, and what they cost to finish and store.
//
// While you write, it only keeps the pen samples. All the work happens in Stop, so that measuring
// does not slow down the pen.

#ifndef FOLIO_INSPECTOR_WRITING_TEST_HPP_
#define FOLIO_INSPECTOR_WRITING_TEST_HPP_

#include <array>
#include <cstddef>
#include <string>
#include <vector>

#include "folio_sketch.hpp"

namespace Folio::V2 {

enum class Handwriting { Print, Cursive };

struct WritingStats {
  size_t strokes = 0;

  // Speed of writing. Pauses longer than WritingTest::kPauseSec are left out.
  double writingSec = 0.0;
  double strokesPerSec = 0.0;
  double penDownPercent = 0.0;  // How much of that time the pen touched the page
  double samplesPerSec = 0.0;   // While the pen is down

  // One stroke
  double averageSec = 0.0;
  double medianSec = 0.0;
  double longestSec = 0.0;
  double averageMm = 0.0;
  double longestMm = 0.0;

  // What the library does with it, with smoothing and simplification on
  double averageSamples = 0.0;
  double averagePoints = 0.0;       // Kept after the clean-up
  double averageStoredBytes = 0.0;  // The points and everything stored once per stroke
  double averagePenUpMs = 0.0;      // The clean-up
  double worstPenUpMs = 0.0;

  // The same handwriting, going on without a pause
  double hoursTo100kStrokes = 0.0;
  double mbFor100k = 0.0;
};

class WritingTest {
 private:
  using Samples = std::vector<StylusInputPoint>;

  std::vector<Samples> m_strokes;       // Of the test that is running
  std::array<WritingStats, 2> m_stats;  // The last result for each kind of handwriting
  Handwriting m_kind = Handwriting::Print;
  bool m_isRunning = false;

 public:
  static constexpr double kPauseSec = 2.0;

  void Start(Handwriting kind);

  // Ends the test and fills in the statistics. The samples are thrown away: only numbers are kept.
  void Stop(const InkingConfig& settings);

  // Call this with every finished stroke. Ignored while no test is running.
  void AddStroke(const std::vector<StylusInputPoint>& samples);

  [[nodiscard]] bool IsRunning() const noexcept { return m_isRunning; }
  [[nodiscard]] Handwriting GetKind() const noexcept { return m_kind; }
  [[nodiscard]] size_t GetStrokeCount() const noexcept { return m_strokes.size(); }

  // All zero if that kind has not been tested yet
  [[nodiscard]] const WritingStats& GetStats(Handwriting kind) const {
    return m_stats[static_cast<size_t>(kind)];
  }

  // Both results as a table in plain text
  [[nodiscard]] std::string GetReport() const;
};

// The rows of the table, shared by the screen and the report
struct WritingRow {
  const char* label;
  const char* format;
  double WritingStats::* value;
};
[[nodiscard]] const std::vector<WritingRow>& GetWritingRows();

}  // namespace Folio::V2

#endif  // FOLIO_INSPECTOR_WRITING_TEST_HPP_
