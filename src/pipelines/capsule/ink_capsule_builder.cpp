/**
 * @file src/pipelines/capsule/ink_capsule_builder.cpp
 * @brief Draws plain lines as capsules: solid, dashed and dotted.
 *
 * Brushes with coats are drawn by brush_capsule_builder.cpp.
 */

#include <algorithm>
#include <cmath>
#include <vector>

#include "core/damaged_points.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio {

// The fast path for ordinary pens.
void CapsuleBuilder::BuildCapsuleInstances(std::span<const StrokePoint> points, uint32_t colorRgba,
                                           std::vector<CapsuleInstance>& outInstances,
                                           size_t fromSegment) {
  if (points.empty()) {
    outInstances.clear();
    return;
  }
  const auto capsule = [colorRgba](const StrokePoint& a, const StrokePoint& b) {
    return CapsuleInstance{{static_cast<float>(a.x), static_cast<float>(a.y)},
                           {static_cast<float>(b.x), static_cast<float>(b.y)},
                           {std::max(a.r, 0.0f), std::max(b.r, 0.0f)},
                           colorRgba,
                           colorRgba};
  };

  // A tap: a dot, which is a capsule that starts and ends at the same place
  if (points.size() == 1) {
    outInstances.assign(1, capsule(points[0], points[0]));
    return;
  }

  // One capsule between every two points. Those before fromSegment are already right; while
  // drawing, that is nearly all of them, so each new pen sample costs the same however long the
  // stroke is.
  const size_t count = points.size() - 1;
  if (fromSegment >= count) return;
  outInstances.resize(count);
  for (size_t i = fromSegment; i < count; ++i) outInstances[i] = capsule(points[i], points[i + 1]);
}

// Cuts the line into dashes and dots.
void CapsuleBuilder::BuildPatternedCapsules(std::span<const StrokePoint> points, uint32_t colorRgba,
                                            StrokePattern pattern,
                                            std::vector<CapsuleInstance>& outInstances,
                                            double nominalRadiusMm) {
  const bool patterned = pattern == StrokePattern::Dashed || pattern == StrokePattern::Dotted ||
                         pattern == StrokePattern::DashDot;
  if (!patterned || points.size() < 2) {
    BuildCapsuleInstances(points, colorRgba, outInstances);
    return;
  }
  outInstances.clear();

  // Everything below is in proportion to the thickness of the line
  double radius = nominalRadiusMm;
  if (radius <= 0.0) {
    for (const auto& p : points) radius += p.r;
    radius /= static_cast<double>(points.size());
  }

  // The same proportions as the vector outline (ink_generator_patterns.cpp), so exports match.
  // A cycle is an inked length (0 = a dot) followed by the distance to the next inked part.
  struct Part {
    double ink, advance;
  };
  Part cycle[2];
  size_t parts = 1;
  if (pattern == StrokePattern::Dotted) {
    cycle[0] = {0.0, std::max(0.6, radius * 4.4)};
  } else if (pattern == StrokePattern::Dashed) {
    const double dash = std::max(1.8, radius * 8.0);
    cycle[0] = {dash, dash + std::max(1.2, radius * 4.5)};
  } else {
    const double dash = std::max(2.0, radius * 9.0), gap = std::max(1.0, radius * 3.5);
    cycle[0] = {dash, dash + gap};
    cycle[1] = {0.0, gap};
    parts = 2;
  }

  // A damaged point can make the line absurdly long. Draw it solid then, like the vector outline.
  double lineLength = 0.0;
  for (size_t i = 1; i < points.size(); ++i) {
    lineLength += std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
  }
  if (!(lineLength / cycle[0].advance <= kMaxMarksPerLine)) {  // Also when it is not a number
    BuildCapsuleInstances(points, colorRgba, outInstances);
    return;
  }

  const auto emit = [&](double ax, double ay, float ar, double bx, double by, float br) {
    outInstances.push_back(
        CapsuleInstance{CapsuleVec2(static_cast<float>(ax), static_cast<float>(ay)),
                        CapsuleVec2(static_cast<float>(bx), static_cast<float>(by)),
                        CapsuleVec2(ar, br), colorRgba, colorRgba});
  };

  // Walk along the line, drawing the inked parts. A dash that spans several segments is drawn as
  // one capsule in each.
  size_t part = 0;
  double partStart = 0.0;  // Distance along the line where the current part begins
  double segStart = 0.0;   // And where this segment begins
  for (size_t i = 0; i + 1 < points.size(); ++i) {
    const StrokePoint &a = points[i], &b = points[i + 1];
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    if (length < 1e-7) continue;
    const double segEnd = segStart + length;
    while (partStart <= segEnd) {
      const double from = std::max(partStart, segStart),
                   to = std::min(partStart + cycle[part].ink, segEnd);
      const double t0 = (from - segStart) / length, t1 = (std::max(from, to) - segStart) / length;
      if (to >= from) {
        const auto radiusAt = [&](double t) { return a.r + static_cast<float>(t) * (b.r - a.r); };
        emit(a.x + t0 * (b.x - a.x), a.y + t0 * (b.y - a.y), radiusAt(t0), a.x + t1 * (b.x - a.x),
             a.y + t1 * (b.y - a.y), radiusAt(t1));
      }
      if (partStart + cycle[part].ink > segEnd) break;  // the dash continues on the next segment
      partStart += cycle[part].advance;
      part = (part + 1) % parts;
    }
    segStart = segEnd;
  }
}

}  // namespace Folio
