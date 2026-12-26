#include "inspectorV2.0/writing_test.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>

namespace Folio::V2 {
namespace {

double LengthMm(const std::vector<StylusInputPoint>& samples) {
  double length = 0.0;
  for (size_t i = 1; i < samples.size(); ++i) {
    length += std::hypot(samples[i].x - samples[i - 1].x, samples[i].y - samples[i - 1].y);
  }
  return length;
}

}  // namespace

void WritingTest::Start(Handwriting kind) {
  m_strokes.clear();
  m_kind = kind;
  m_isRunning = true;
}

void WritingTest::AddStroke(const std::vector<StylusInputPoint>& samples) {
  if (m_isRunning && !samples.empty()) m_strokes.push_back(samples);
}

void WritingTest::Stop(const InkingConfig& settings) {
  if (!m_isRunning) return;
  m_isRunning = false;

  WritingStats stats;
  stats.strokes = m_strokes.size();
  if (m_strokes.empty()) {
    m_stats[static_cast<size_t>(m_kind)] = stats;
    return;
  }

  // The strokes are written once more, with the settings a document would use
  InkingConfig cleanUp = settings;
  cleanUp.dynamics.enableGaussianRadiusSmoothing = true;
  cleanUp.postProcessing.enableSimplification = true;
  Pen pen;
  pen.SetSettings(cleanUp);

  std::vector<double> durations;
  double penDownSec = 0.0, samples = 0.0, points = 0.0, bytes = 0.0, penUpMs = 0.0, mm = 0.0;
  for (size_t i = 0; i < m_strokes.size(); ++i) {
    const Samples& stroke = m_strokes[i];
    const double duration = stroke.back().timestampSec - stroke.front().timestampSec;
    durations.push_back(duration);
    penDownSec += duration;
    stats.writingSec += duration;
    if (i > 0) {
      const double gap = stroke.front().timestampSec - m_strokes[i - 1].back().timestampSec;
      if (gap > 0.0 && gap <= kPauseSec) stats.writingSec += gap;
    }

    const double length = LengthMm(stroke);
    mm += length;
    stats.longestMm = std::max(stats.longestMm, length);
    samples += static_cast<double>(stroke.size());

    pen.Down(stroke.front(), Brush{});
    pen.Move(std::span(stroke).subspan(1));
    const auto start = std::chrono::steady_clock::now();
    const Stroke finished = pen.Up();
    const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - start;
    penUpMs += took.count();
    stats.worstPenUpMs = std::max(stats.worstPenUpMs, took.count());
    points += static_cast<double>(finished.points.size());
    bytes += static_cast<double>(sizeof(Stroke) + finished.points.size() * sizeof(StrokePoint));
  }

  const double count = static_cast<double>(m_strokes.size());
  std::sort(durations.begin(), durations.end());
  stats.averageSec = penDownSec / count;
  stats.medianSec = durations[durations.size() / 2];
  stats.longestSec = durations.back();
  stats.averageMm = mm / count;
  stats.averageSamples = samples / count;
  stats.averagePoints = points / count;
  stats.averageStoredBytes = bytes / count;
  stats.averagePenUpMs = penUpMs / count;
  if (penDownSec > 0.0) stats.samplesPerSec = (samples - count) / penDownSec;
  if (stats.writingSec > 0.0) {
    stats.strokesPerSec = count / stats.writingSec;
    stats.penDownPercent = 100.0 * penDownSec / stats.writingSec;
    stats.hoursTo100kStrokes = 100000.0 / stats.strokesPerSec / 3600.0;
  }
  stats.mbFor100k = stats.averageStoredBytes * 100000.0 / 1e6;

  m_stats[static_cast<size_t>(m_kind)] = stats;
  m_strokes.clear();
}

const std::vector<WritingRow>& GetWritingRows() {
  static const std::vector<WritingRow> rows = {
      {"Writing time, s", "%.1f", &WritingStats::writingSec},
      {"Strokes per second", "%.2f", &WritingStats::strokesPerSec},
      {"Pen on the page, %", "%.0f", &WritingStats::penDownPercent},
      {"Average stroke, s", "%.2f", &WritingStats::averageSec},
      {"Median stroke, s", "%.2f", &WritingStats::medianSec},
      {"Longest stroke, s", "%.2f", &WritingStats::longestSec},
      {"Average stroke, mm", "%.1f", &WritingStats::averageMm},
      {"Longest stroke, mm", "%.1f", &WritingStats::longestMm},
      {"Pen samples per second", "%.0f", &WritingStats::samplesPerSec},
      {"Samples per stroke", "%.0f", &WritingStats::averageSamples},
      {"Points kept per stroke", "%.0f", &WritingStats::averagePoints},
      {"Stored bytes per stroke", "%.0f", &WritingStats::averageStoredBytes},
      {"Pen up, average ms", "%.3f", &WritingStats::averagePenUpMs},
      {"Pen up, worst ms", "%.3f", &WritingStats::worstPenUpMs},
      {"Hours to 100k strokes", "%.1f", &WritingStats::hoursTo100kStrokes},
      {"MB for 100k strokes", "%.0f", &WritingStats::mbFor100k},
  };
  return rows;
}

std::string WritingTest::GetReport() const {
  char line[128];
  std::string report;
  const auto add = [&](const char* label, const char* print, const char* cursive) {
    std::snprintf(line, sizeof(line), "%-26s %12s %12s\n", label, print, cursive);
    report += line;
  };

  const WritingStats& print = GetStats(Handwriting::Print);
  const WritingStats& cursive = GetStats(Handwriting::Cursive);
  add("", "Print", "Cursive");
  add("Strokes", std::to_string(print.strokes).c_str(), std::to_string(cursive.strokes).c_str());
  for (const WritingRow& row : GetWritingRows()) {
    char a[32], b[32];
    std::snprintf(a, sizeof(a), row.format, print.*row.value);
    std::snprintf(b, sizeof(b), row.format, cursive.*row.value);
    add(row.label, a, b);
  }
  return report;
}

}  // namespace Folio::V2
