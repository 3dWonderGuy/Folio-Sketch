#include "inspector/tabs/speed_test.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <utility>

#include "inspector/stopwatch.hpp"
#include "inspector/view.hpp"

namespace Inspector {
namespace {

constexpr double kSamplesPerSec = 240.0;  // As many as a good pen sends
constexpr int kSamplesPerFrame = 4;       // On a screen that refreshes 60 times a second
constexpr double kFrameLimitMs = 8.3;     // The time between two frames at 120 Hz

template <typename Work>
double MeasureMs(Work&& work) {
  const Stopwatch watch;
  work();
  return watch.GetMs();
}

// Loops like a row of the letter e. `variant` makes strokes differ a little.
std::vector<Folio::StylusInputPoint> MakeSamples(double strokeSec, int variant) {
  std::vector<Folio::StylusInputPoint> samples;
  const int count = static_cast<int>(strokeSec * kSamplesPerSec);
  for (int i = 0; i < count; ++i) {
    const double time = i / kSamplesPerSec;
    const double turn = 2.0 * std::numbers::pi * 4.0 * time + variant;  // 4 loops a second
    Folio::StylusInputPoint sample;
    sample.x = 10.0 * time + 1.0 * std::sin(turn);
    sample.y = 1.8 * std::cos(turn);
    sample.timestampSec = 1.0 + time;
    sample.pressure = static_cast<float>(0.5 + 0.2 * std::sin(turn * 0.5));
    samples.push_back(sample);
  }
  return samples;
}

}  // namespace

std::vector<Folio::Stroke> MakeHandwriting(size_t count, Folio::Point2D corner,
                                           const Folio::Brush& brush,
                                           const Folio::InkingConfig& settings) {
  // A few strokes are really written, and the page is filled with copies of them
  constexpr int kVariants = 20;
  std::vector<Folio::Stroke> written;
  Folio::Pen pen;
  pen.SetSettings(settings);
  for (int i = 0; i < kVariants; ++i) {
    const auto samples = MakeSamples(0.5, i);
    pen.Down(samples.front(), brush);
    pen.Move(std::span(samples).subspan(1));
    written.push_back(pen.Up());
  }

  constexpr size_t kPerLine = 25;
  constexpr double kStepMm = 8.0;
  std::vector<Folio::Stroke> page;
  page.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    Folio::Stroke stroke = written[i % kVariants];
    const double x = corner.x + kStepMm * (static_cast<double>(i % kPerLine) + 0.5);
    const double y = corner.y + kStepMm * (static_cast<double>(i / kPerLine) + 0.5);
    for (auto* points : {&stroke.points, &stroke.rawPoints}) {
      for (Folio::StrokePoint& point : *points) {
        point.x += x;
        point.y += y;
      }
    }
    page.push_back(std::move(stroke));
  }
  return page;
}

size_t GetMemoryUse(const Folio::Stroke& stroke) {
  return sizeof(stroke) +
         (stroke.points.capacity() + stroke.rawPoints.capacity()) * sizeof(Folio::StrokePoint);
}

void SpeedTest::Start(const Folio::Brush& brush, const Folio::InkingConfig& settings) {
  m_brush = brush;
  m_settings = settings;
  m_results.clear();
  m_step = 0;
}

void SpeedTest::Continue() {
  if (!IsRunning()) return;
  switch (m_step++) {
    case 0:
      break;  // Lets the window show that the test started
    case 1:
      MeasureWriting(0.5, 20, "Short stroke: frame", "Short stroke: pen up");
      break;
    case 2:
      MeasureWriting(10.0, 1, "10 s stroke: frame", "10 s stroke: pen up");
      break;
    default:
      MeasurePage();
      break;
  }
}

void SpeedTest::MeasureWriting(double strokeSec, int times, const char* frameName,
                               const char* upName) {
  Folio::Pen pen;
  pen.SetSettings(m_settings);
  double slowestFrameMs = 0.0;
  double upMs = 0.0;

  for (int i = 0; i < times; ++i) {
    const auto samples = MakeSamples(strokeSec, i);
    pen.Down(samples.front(), m_brush);
    for (size_t next = 1; next < samples.size(); next += kSamplesPerFrame) {
      const size_t count = std::min<size_t>(kSamplesPerFrame, samples.size() - next);
      const auto fresh = std::span(samples).subspan(next, count);
      const double ms = MeasureMs([&] {
        pen.Move(fresh);
        pen.Frame(fresh.back().timestampSec);
      });
      slowestFrameMs = std::max(slowestFrameMs, ms);
    }
    upMs += MeasureMs([&] { pen.Up(); }) / times;
  }
  m_results.push_back({frameName, slowestFrameMs, "%.2f ms", kFrameLimitMs});
  m_results.push_back({upName, upMs, "%.2f ms", kFrameLimitMs});
}

void SpeedTest::MeasurePage() {
  constexpr size_t kStrokes = 1000;
  const auto page = MakeHandwriting(kStrokes, {}, m_brush, m_settings);

  // Written to a volatile, or the compiler could leave the work out
  volatile size_t unused = 0;
  const double drawMs = MeasureMs([&] {
    for (const Folio::Stroke& stroke : page)
      unused = Folio::Draw(stroke, m_settings).capsules.size();
  });
  const double eraserMs = MeasureMs([&] {
    for (const Folio::Stroke& stroke : page) {
      unused = Folio::Touches(stroke, {50.0, 50.0}, {52.0, 52.0}, 1.5);
    }
  });

  // The same page zoomed out, with only the detail that can be seen
  struct Size {
    double zoom;
    const char* timeName;
    const char* capsulesName;
  };
  constexpr Size kSizes[] = {{1.0, "Ink at 100 %", "Capsules at 100 %"},
                             {0.5, "Ink at 50 %", "Capsules at 50 %"},
                             {0.25, "Ink at 25 %", "Capsules at 25 %"},
                             {0.1, "Ink at 10 %", "Capsules at 10 %"},
                             {0.05, "Ink at 5 %", "Capsules at 5 %"}};
  std::vector<Result> sizes;
  for (const Size& size : kSizes) {
    const Folio::DrawDetail detail{size.zoom < 1.0 ? size.zoom * View{}.pixelsPerMm : 0.0};
    size_t capsules = 0;
    const double ms = MeasureMs([&] {
      for (const Folio::Stroke& stroke : page) {
        capsules += Folio::Draw(stroke, detail, m_settings).capsules.size();
      }
    });
    sizes.push_back({size.timeName, ms, "%.1f ms", 0.0});
    sizes.push_back({size.capsulesName, static_cast<double>(capsules) / kStrokes, "%.0f a stroke",
                     0.0});
  }

  size_t bytes = 0;
  for (const Folio::Stroke& stroke : page) bytes += GetMemoryUse(stroke);

  m_results.push_back({"Ink of 1,000 strokes", drawMs, "%.1f ms", 0.0});
  m_results.push_back({"Erase among 1,000", eraserMs, "%.2f ms", kFrameLimitMs});
  m_results.push_back({"Store 1,000 strokes", bytes / 1e6, "%.1f MB", 0.0});
  m_results.insert(m_results.end(), sizes.begin(), sizes.end());
}

}  // namespace Inspector
