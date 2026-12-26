// Outlines of dotted, dashed and dash-dot lines.
//
// Everything is measured along the line, not per point: the pen leaves more points where it moves
// slowly, and the pattern must stay even there. Lengths grow with the stroke's radius, so a thick
// line has long dashes and wide gaps.

#include "pipelines/vector/ink_generator.hpp"
#include "core/damaged_points.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Folio {
namespace {

// A line that can be asked for the point at any distance from its start, in mm. Keeps a reference
// to the points, so it must not outlive them. Needs at least one point.
class MeasuredLine {
 public:
  explicit MeasuredLine(const std::vector<StrokePoint>& pts)
      : m_pts(pts), m_distance(pts.size(), 0.0) {
    for (size_t i = 1; i < pts.size(); ++i) {
      m_distance[i] =
          m_distance[i - 1] + std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
    }
    float sum = 0.0f;
    for (const auto& pt : pts) sum += pt.r;
    m_averageRadius = sum / static_cast<float>(pts.size());
  }

  [[nodiscard]] double Length() const { return m_distance.back(); }
  [[nodiscard]] double AverageRadius() const { return m_averageRadius; }
  [[nodiscard]] const StrokePoint& Start() const { return m_pts.front(); }

  // The point at this distance, which usually lies between two of the stroke's own points
  [[nodiscard]] StrokePoint At(double distance) const {
    distance = std::clamp(distance, 0.0, Length());
    const size_t next = FirstAfter(distance);
    if (next >= m_pts.size()) return m_pts.back();
    const StrokePoint& a = m_pts[next - 1];
    const StrokePoint& b = m_pts[next];

    // How far from a to b, 0 to 1
    const double span = m_distance[next] - m_distance[next - 1];
    const double t =
        span > 1e-7 ? std::clamp((distance - m_distance[next - 1]) / span, 0.0, 1.0) : 0.0;
    const float tf = static_cast<float>(t);
    return StrokePoint(a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.r + tf * (b.r - a.r),
                       a.pressure + tf * (b.pressure - a.pressure));
  }

  // The piece between two distances. It keeps the points in between, so it follows the curve.
  [[nodiscard]] std::vector<StrokePoint> Piece(double from, double to) const {
    std::vector<StrokePoint> piece{At(from)};
    for (size_t i = FirstAfter(from); i < m_pts.size() && m_distance[i] < to; ++i)
      piece.push_back(m_pts[i]);
    piece.push_back(At(to));
    return piece;
  }

 private:
  // The first of the stroke's points that lies beyond this distance. Never the very first point,
  // which is at 0.
  [[nodiscard]] size_t FirstAfter(double distance) const {
    return static_cast<size_t>(std::upper_bound(m_distance.begin(), m_distance.end(), distance) -
                               m_distance.begin());
  }

  const std::vector<StrokePoint>& m_pts;
  std::vector<double> m_distance;  // From the start of the line to each point, mm
  double m_averageRadius = 0.0;    // Dash lengths follow this, so they stay the same along the line
};

constexpr double kNoDot = -1.0;

// Whether a pattern that repeats every cycleLength mm can be laid along the line. False for a line
// that a damaged point makes absurdly long, or whose length is not a number.
bool CanRepeat(const MeasuredLine& line, double cycleLength) {
  return line.Length() / cycleLength <= kMaxMarksPerLine;
}

// Draws dashes of dashLength, one every cycleLength, each with round ends. dotAt is where in the
// cycle a dot goes, or kNoDot.
InkPath BuildDashes(const MeasuredLine& line, double dashLength, double cycleLength, double dotAt,
                    double toleranceMm) {
  InkPath path;
  // All points on one spot: a single dot
  if (line.Length() < 1e-5) {
    path.addCircle(line.Start().x, line.Start().y, line.Start().r);
    return path;
  }
  for (double start = 0.0; start < line.Length(); start += cycleLength) {
    const double end = std::min(line.Length(), start + dashLength);
    path.add_path(InkGenerator::BuildSolidRibbon(line.Piece(start, end), CapType::Round,
                                                 /*isClosedPolygon=*/false, toleranceMm));

    // The dot, when there is still line left for it
    if (dotAt != kNoDot && start + dotAt <= line.Length()) {
      const StrokePoint dot = line.At(start + dotAt);
      path.addCircle(dot.x, dot.y, dot.r);
    }
  }
  return path;
}

}  // namespace

// Calls the function for each pattern
InkPath InkGenerator::ApplyDiscontinuousPattern(const std::vector<StrokePoint>& pts,
                                                StrokePattern pattern, double toleranceMm) {
  switch (pattern) {
    case StrokePattern::Dotted:
      return BuildDottedPattern(pts);
    case StrokePattern::Dashed:
      return BuildDashedPattern(pts, toleranceMm);
    case StrokePattern::DashDot:
      return BuildDashDotPattern(pts, toleranceMm);
    case StrokePattern::Solid:
    default:
      return BuildSolidRibbon(pts, CapType::Round, false, toleranceMm);
  }
}

// A circle every 4.4 radii along the line, at least 0.6 mm apart
InkPath InkGenerator::BuildDottedPattern(const std::vector<StrokePoint>& pts) {
  if (pts.empty()) return {};
  constexpr double kMinSpacingMm = 0.6;
  const MeasuredLine line(pts);
  if (!CanRepeat(line, kMinSpacingMm)) return BuildSolidRibbon(pts);

  InkPath path;
  for (double at = 0.0; at <= line.Length();) {
    const StrokePoint dot = line.At(at);
    path.addCircle(dot.x, dot.y, dot.r);
    at += std::max(kMinSpacingMm, dot.r * 4.4);
  }
  return path;
}

// Dash, gap, and so on
InkPath InkGenerator::BuildDashedPattern(const std::vector<StrokePoint>& pts, double toleranceMm) {
  if (pts.empty()) return {};
  const MeasuredLine line(pts);
  const double dash = std::max(1.8, line.AverageRadius() * 8.0);
  const double gap = std::max(1.2, line.AverageRadius() * 4.5);
  if (!CanRepeat(line, dash + gap))
    return BuildSolidRibbon(pts, CapType::Round, false, toleranceMm);
  return BuildDashes(line, dash, dash + gap, kNoDot, toleranceMm);
}

// Dash, gap, dot, gap, and so on
InkPath InkGenerator::BuildDashDotPattern(const std::vector<StrokePoint>& pts, double toleranceMm) {
  if (pts.empty()) return {};
  const MeasuredLine line(pts);
  const double dash = std::max(2.0, line.AverageRadius() * 9.0);
  const double gap = std::max(1.0, line.AverageRadius() * 3.5);
  if (!CanRepeat(line, dash + gap + gap))
    return BuildSolidRibbon(pts, CapType::Round, false, toleranceMm);
  return BuildDashes(line, dash, dash + gap + gap, dash + gap, toleranceMm);
}

}  // namespace Folio
