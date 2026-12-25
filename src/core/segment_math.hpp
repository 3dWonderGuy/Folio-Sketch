// Where a point falls along a straight line: the one formula that erasing, shape recognition, fills
// and snow all need to find the nearest spot on a piece of ink.

#ifndef FOLIO_CORE_SEGMENT_MATH_HPP_
#define FOLIO_CORE_SEGMENT_MATH_HPP_

#include <algorithm>

namespace Folio {

// The nearest spot on a line to a point: 0 at the line's start, 1 at its end, in between otherwise.
// (px, py) is the point and (dx, dy) the line's end, both measured from its start. lengthSq is the
// line's length squared, passed in because callers test many points against one line.
// A line of no length is a single spot, and gives 0.
template <typename T>
[[nodiscard]] constexpr T NearestOnSegment(T px, T py, T dx, T dy, T lengthSq) noexcept {
  if (lengthSq <= T(1e-12)) return T(0);
  return std::clamp((px * dx + py * dy) / lengthSq, T(0), T(1));
}

}  // namespace Folio

#endif  // FOLIO_CORE_SEGMENT_MATH_HPP_
