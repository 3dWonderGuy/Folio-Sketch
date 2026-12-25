// Clean-up of a finished stroke. See stroke_post_processor.hpp.

#include "engine/post_processing/stroke_post_processor.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

#include "core/segment_math.hpp"

namespace Folio {
namespace {

// A straight piece that could replace the points between its two ends
struct Chord {
  const StrokePoint& from;
  const StrokePoint& to;
  double dx, dy, lengthSq, length;

  Chord(const StrokePoint& a, const StrokePoint& b)
      : from(a),
        to(b),
        dx(b.x - a.x),
        dy(b.y - a.y),
        lengthSq(dx * dx + dy * dy),
        length(std::sqrt(lengthSq)) {}
};

// How badly a chord fits one point, by place and by width. Above 1 means over a limit.
double FitError(const Chord& chord, const StrokePoint& p, double toleranceMm,
                float radiusTolerance) {
  // distance: how far p is from the chord. along: where p sits on it, 0 at one end, 1 at the other
  double distance = 0.0;
  double along = 0.0;
  if (chord.lengthSq < 1e-12) {  // Both ends in one place, as in a closed loop
    distance = std::hypot(p.x - chord.from.x, p.y - chord.from.y);
  } else {
    const double px = p.x - chord.from.x, py = p.y - chord.from.y;
    distance = std::abs(px * chord.dy - py * chord.dx) / chord.length;
    along = NearestOnSegment(px, py, chord.dx, chord.dy, chord.lengthSq);
  }

  // Without this point, the width here would change evenly from one end to the other.
  // The allowed difference grows with the width.
  const double evenRadius = chord.from.r + (chord.to.r - chord.from.r) * along;
  const double allowed =
      std::max(1e-4, static_cast<double>(radiusTolerance) * std::max<double>(p.r, evenRadius));

  return std::max(distance / toleranceMm, std::abs(p.r - evenRadius) / allowed);
}

// How far past the allowed turn the line's step from `before` to `p` points away from the chord.
// Measured in cosines; 0 or less is within the limit. Without this check a smooth curve could
// turn into a few flat sides that are each close enough.
double TurnExcess(const Chord& chord, const StrokePoint& before, const StrokePoint& p,
                  double cosMaxTurn) {
  if (chord.length <= 1e-9) return 0.0;
  const double sx = p.x - before.x, sy = p.y - before.y;
  const double step = std::hypot(sx, sy);
  if (step <= 1e-9) return 0.0;
  // A smaller cosine is a larger angle
  return cosMaxTurn - (sx * chord.dx + sy * chord.dy) / (step * chord.length);
}

}  // namespace

// The Ramer-Douglas-Peucker method: try one straight piece from end to end. If some point does not
// fit, keep that point, and try again on the two halves.
std::vector<StrokePoint> StrokePostProcessor::Simplify(const std::vector<StrokePoint>& points,
                                                       float toleranceMm, float maxTurnDeg,
                                                       float radiusTolerance) {
  if (points.size() <= 2 || toleranceMm <= 0.0f) return points;

  const std::size_t n = points.size();
  std::vector<bool> keep(n, false);
  keep[0] = true;
  keep[n - 1] = true;

  // Ranges still to check. A list of our own, not recursion, so a long stroke cannot overflow.
  std::vector<std::pair<std::size_t, std::size_t>> ranges;
  ranges.reserve(64);
  ranges.push_back({0, n - 1});

  const double cosMaxTurn = std::cos(static_cast<double>(maxTurnDeg) * std::numbers::pi / 180.0);

  while (!ranges.empty()) {
    const auto [first, last] = ranges.back();
    ranges.pop_back();
    if (last <= first + 1) continue;  // Nothing in between

    const Chord chord(points[first], points[last]);
    double worstError = 0.0;
    std::size_t worstPoint = first;
    double worstTurn = 0.0;
    std::size_t turnPoint = first;

    for (std::size_t i = first + 1; i < last; ++i) {
      const double error = FitError(chord, points[i], toleranceMm, radiusTolerance);
      if (error > worstError) {
        worstError = error;
        worstPoint = i;
      }
      const double turn = TurnExcess(chord, points[i - 1], points[i], cosMaxTurn);
      if (turn > worstTurn) {
        worstTurn = turn;
        turnPoint = i;
      }
    }

    if (worstError <= 1.0 && worstTurn <= 0.0) continue;  // The chord is good enough

    // A turn alone can force a split, but the split is made where place or width fits worst.
    // Splitting at the worst turn would land near an end of a curve and keep far more points.
    // Only if every point lies on the chord, as on a line doubling back, does the turn decide.
    if (worstError <= 1e-9) worstPoint = turnPoint;
    keep[worstPoint] = true;
    ranges.push_back({first, worstPoint});
    ranges.push_back({worstPoint, last});
  }

  std::vector<StrokePoint> result;
  result.reserve(n);
  for (std::size_t i = 0; i < n; ++i) {
    if (keep[i]) result.push_back(points[i]);
  }
  return result;
}

// A Gaussian blur of the width. Nearness is measured in mm along the line, not in points, so the
// result does not depend on how fast the pen moved.
void StrokePostProcessor::SmoothRadiiGaussian(std::vector<StrokePoint>& points, float sigmaMm,
                                              int passes) noexcept {
  const std::size_t n = points.size();
  if (n < 3 || sigmaMm <= 0.01f || passes <= 0) return;

  // Work buffers that keep their memory between strokes, one set per thread
  thread_local std::vector<float> distances;  // From the start of the stroke to each point, mm
  thread_local std::vector<float> radii;      // Before a pass
  thread_local std::vector<float> smoothed;   // After a pass

  distances.assign(n, 0.0f);
  radii.resize(n);
  smoothed.resize(n);
  for (std::size_t i = 1; i < n; ++i) {
    distances[i] = distances[i - 1] + static_cast<float>(std::hypot(points[i].x - points[i - 1].x,
                                                                    points[i].y - points[i - 1].y));
  }
  for (std::size_t i = 0; i < n; ++i) radii[i] = points[i].r;

  const float twoSigmaSq = 2.0f * sigmaMm * sigmaMm;
  // Points further away than this count for next to nothing, so the search stops there
  const float reach = 3.0f * sigmaMm;

  for (int pass = 0; pass < passes; ++pass) {
    for (std::size_t i = 0; i < n; ++i) {
      float weightSum = 0.0f;
      float radiusSum = 0.0f;
      // Adds one neighbour's radius. False once it is out of reach.
      const auto add = [&](std::size_t j, float distance) {
        if (distance > reach) return false;
        const float weight = std::exp(-(distance * distance) / twoSigmaSq);
        weightSum += weight;
        radiusSum += radii[j] * weight;
        return true;
      };
      // Backwards from the point itself, then forwards
      for (std::size_t j = i + 1; j-- > 0;) {
        if (!add(j, distances[i] - distances[j])) break;
      }
      for (std::size_t j = i + 1; j < n; ++j) {
        if (!add(j, distances[j] - distances[i])) break;
      }
      smoothed[i] = weightSum > 1e-5f ? radiusSum / weightSum : radii[i];
    }
    std::swap(radii, smoothed);
  }

  for (std::size_t i = 0; i < n; ++i) points[i].r = radii[i];
}

}  // namespace Folio
