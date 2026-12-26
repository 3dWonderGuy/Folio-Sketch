// Protection against damaged data, such as a broken file with a point that is not a number or lies
// kilometers away. No pen makes these, but one of them must not crash or freeze the app.
//
// Code that puts marks along a line (dashes, stamps, dabs) leaves out the unusable points and
// limits how many marks one line can get.

#ifndef FOLIO_CORE_DAMAGED_POINTS_HPP_
#define FOLIO_CORE_DAMAGED_POINTS_HPP_

#include <algorithm>
#include <cmath>
#include <iterator>
#include <span>
#include <vector>

#include "core/ink_stroke_data.hpp"

namespace Folio {

// The most dashes, dots or stamps on one line. With marks 1 mm apart that is a line of 50 meters.
inline constexpr double kMaxMarksPerLine = 50000.0;

// False for a place that no real drawing has: not a number, or more than 100 km away.
[[nodiscard]] inline bool IsUsable(Point2D p) noexcept {
  constexpr double kFarthestMm = 1e8;
  return std::abs(p.x) <= kFarthestMm && std::abs(p.y) <= kFarthestMm;
}

// The same for a point of a stroke, with everything the pen measured there.
[[nodiscard]] inline bool IsUsable(const StrokePoint& p) noexcept {
  return IsUsable(Point2D{p.x, p.y}) &&
         std::isfinite(p.r + p.pressure + p.tiltX + p.tiltY + p.speed);
}

// True for nearly every line, so the caller can use it as it is, without copying.
template <typename Point>
[[nodiscard]] bool AllUsable(std::span<const Point> points) {
  return std::all_of(points.begin(), points.end(), [](const Point& p) { return IsUsable(p); });
}

// A copy without the unusable points.
template <typename Point>
[[nodiscard]] std::vector<Point> KeepUsable(std::span<const Point> points) {
  std::vector<Point> kept;
  std::copy_if(points.begin(), points.end(), std::back_inserter(kept),
               [](const Point& p) { return IsUsable(p); });
  return kept;
}

}  // namespace Folio

#endif  // FOLIO_CORE_DAMAGED_POINTS_HPP_
