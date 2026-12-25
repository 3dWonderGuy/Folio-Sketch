// Eraser and tap geometry: did a circle touch a stroke, and what is left after cutting it out.
//
// Where it sits: after a stroke is finished. InkEngine::BuildHitTestSegments() turns its points
// into segments, and the app runs those through the two classes here. The app decides which
// strokes to test and what to do with the result (see docs/BOUNDARY.md).
//
// All coordinates, widths and radii are in world mm. A segment's width is the ink's full width, so
// a circle touches the ink when it comes within (circle radius + width / 2) of the centerline.

#ifndef FOLIO_CORE_STROKE_COLLISION_HPP_
#define FOLIO_CORE_STROKE_COLLISION_HPP_

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

#include "core/ink_stroke_data.hpp"

namespace Folio {

namespace detail {

// A direction or offset, for the arithmetic below.
struct Vec2 {
  double x = 0.0;
  double y = 0.0;

  constexpr Vec2() noexcept = default;
  constexpr Vec2(double x_in, double y_in) noexcept : x(x_in), y(y_in) {}
  constexpr Vec2(const Point2D& p) noexcept : x(p.x), y(p.y) {}  // Points convert on their own

  [[nodiscard]] constexpr Vec2 operator+(const Vec2& o) const noexcept {
    return {x + o.x, y + o.y};
  }
  [[nodiscard]] constexpr Vec2 operator-(const Vec2& o) const noexcept {
    return {x - o.x, y - o.y};
  }
  [[nodiscard]] constexpr Vec2 operator*(double s) const noexcept { return {x * s, y * s}; }

  [[nodiscard]] constexpr double Dot(const Vec2& o) const noexcept { return x * o.x + y * o.y; }
  [[nodiscard]] constexpr double LengthSq() const noexcept { return x * x + y * y; }
};

}  // namespace detail

// Answers "was this stroke touched?". Changes nothing.
//
// Each test first compares boxes, which is cheap and rules out most segments, and only then
// measures the exact distance. Distances are compared squared to avoid square roots.
class StrokeCollisionEngine {
 private:
  // Distance from point q to the segment p0-p1. out_t is where on the segment the nearest point
  // lies, from 0 (p0) to 1 (p1). The outputs are set only when the circle touches.
  [[nodiscard]] static bool HitTestSegment(const Point2D& p0, const Point2D& p1, float width,
                                           const Point2D& q, double query_radius, float& out_t,
                                           double& out_dist_sq) noexcept {
    const double reach = std::max(0.0, width * 0.5 + query_radius);

    // Quick check: is q even inside the segment's box, grown by the reach?
    if (q.x < std::min(p0.x, p1.x) - reach || q.x > std::max(p0.x, p1.x) + reach ||
        q.y < std::min(p0.y, p1.y) - reach || q.y > std::max(p0.y, p1.y) + reach) {
      return false;
    }

    // Exact check: drop q onto the segment, staying between its ends
    const detail::Vec2 along = detail::Vec2(p1) - detail::Vec2(p0);
    const detail::Vec2 to_q = detail::Vec2(q) - detail::Vec2(p0);
    const double length_sq = along.LengthSq();
    double t = 0.0;  // Stays 0 for a segment of no length
    if (length_sq > 1e-9) t = std::clamp(to_q.Dot(along) / length_sq, 0.0, 1.0);

    const detail::Vec2 nearest = detail::Vec2(p0) + along * t;
    const double dist_sq = (detail::Vec2(q) - nearest).LengthSq();
    if (dist_sq > reach * reach) return false;

    out_t = static_cast<float>(t);
    out_dist_sq = dist_sq;
    return true;
  }

  // Shortest distance, squared, between segments p0-p1 and q0-q1.
  // The nearest points are p0 + s*u and q0 + t*v, with s and t from 0 to 1.
  [[nodiscard]] static double SegmentSegmentDistanceSq(const Point2D& p0, const Point2D& p1,
                                                       const Point2D& q0,
                                                       const Point2D& q1) noexcept {
    const detail::Vec2 u = detail::Vec2(p1) - detail::Vec2(p0);
    const detail::Vec2 v = detail::Vec2(q1) - detail::Vec2(q0);
    const detail::Vec2 w = detail::Vec2(p0) - detail::Vec2(q0);  // From q's start to p's start

    const double uu = u.Dot(u);
    const double uv = u.Dot(v);
    const double vv = v.Dot(v);
    const double uw = u.Dot(w);
    const double vw = v.Dot(w);
    constexpr double kEpsilon = 1e-9;  // Smaller than this counts as zero

    // One or both segments are really single points
    if (uu < kEpsilon && vv < kEpsilon) return w.LengthSq();
    if (uu < kEpsilon) {
      const double t = std::clamp(vw / vv, 0.0, 1.0);
      return (w - v * t).LengthSq();
    }
    if (vv < kEpsilon) {
      const double s = std::clamp(-uw / uu, 0.0, 1.0);
      return (w + u * s).LengthSq();
    }

    const double denom = uu * vv - uv * uv;  // Near zero when the segments are parallel
    double s = 0.0;
    double t = 0.0;
    if (denom < kEpsilon) {
      // Parallel: start from p0 and find the nearest place on q
      t = std::clamp(vw / vv, 0.0, 1.0);
      if (t <= 0.0) {
        s = std::clamp(-uw / uu, 0.0, 1.0);
      } else if (t >= 1.0) {
        s = std::clamp((-uw + uv) / uu, 0.0, 1.0);
      }
    } else {
      // Nearest points of the two endless lines, then pulled back onto the segments
      s = std::clamp((uv * vw - vv * uw) / denom, 0.0, 1.0);
      t = (uv * s + vw) / vv;
      if (t < 0.0) {
        t = 0.0;
        s = std::clamp(-uw / uu, 0.0, 1.0);
      } else if (t > 1.0) {
        t = 1.0;
        s = std::clamp((-uw + uv) / uu, 0.0, 1.0);
      }
    }

    return (w + u * s - v * t).LengthSq();
  }

 public:
  // The closest segment a circle touched.
  struct SegmentHit {
    bool hit = false;         // False: nothing was touched and the rest means nothing
    size_t segmentIndex = 0;  // Which segment
    float t = 0.0f;           // Where on it, from 0 (p0) to 1 (p1)
    double distSq = 0.0;      // Squared distance from the circle's center to it, mm^2
  };

  // For a stroke that is a single dot (a period, a tap). width is its diameter.
  // The dot counts as at least 0.2 mm in reach, so a tiny one can still be picked.
  [[nodiscard]] static bool HitTestPoint(const Point2D& p, float width, double qx, double qy,
                                         double query_radius) noexcept {
    const double reach = std::max(0.2, width * 0.5 + query_radius);
    return (detail::Vec2(p) - detail::Vec2(qx, qy)).LengthSq() <= reach * reach;
  }

  // Circle at (qx, qy) against a whole stroke. For a tap, or an eraser that has just touched down.
  [[nodiscard]] static SegmentHit HitTestStroke(const std::vector<Segment1D>& segments, double qx,
                                                double qy, double query_radius) noexcept {
    SegmentHit best;
    best.distSq = 1e30;
    const Point2D center(qx, qy);

    for (size_t i = 0; i < segments.size(); ++i) {
      const Segment1D& seg = segments[i];
      float t = 0.0f;
      double dist_sq = 0.0;
      if (HitTestSegment(seg.p0, seg.p1, seg.width, center, query_radius, t, dist_sq) &&
          dist_sq < best.distSq) {
        best = {true, i, t, dist_sq};
      }
    }
    return best;
  }

  // A circle moving from w0 to w1 against a whole stroke. For a moving eraser: testing only the
  // positions the pen reported would let a fast swipe jump over thin ink.
  [[nodiscard]] static bool HitTestStrokeSwept(const std::vector<Segment1D>& segments,
                                               const Point2D& w0, const Point2D& w1,
                                               double query_radius) noexcept {
    // The box around the eraser's path
    const double min_x = std::min(w0.x, w1.x);
    const double max_x = std::max(w0.x, w1.x);
    const double min_y = std::min(w0.y, w1.y);
    const double max_y = std::max(w0.y, w1.y);

    for (const Segment1D& seg : segments) {
      const double reach = std::max(0.0, query_radius + seg.width * 0.5);

      // Quick check: do the two boxes overlap?
      if (min_x > std::max(seg.p0.x, seg.p1.x) + reach ||
          max_x < std::min(seg.p0.x, seg.p1.x) - reach ||
          min_y > std::max(seg.p0.y, seg.p1.y) + reach ||
          max_y < std::min(seg.p0.y, seg.p1.y) - reach) {
        continue;
      }

      if (SegmentSegmentDistanceSq(seg.p0, seg.p1, w0, w1) <= reach * reach) return true;
    }
    return false;
  }
};

// The partial eraser: removes what is inside a circle and returns the runs of ink that are left.
// It works on segments, so pressure, tilt, speed and time are not carried over.
class StrokeSlicer {
 private:
  // Where the line through p0-p1 crosses a circle, as positions on the segment: t1 is the way in,
  // t2 the way out. Either can lie outside 0..1, meaning beyond the segment's ends.
  struct CircleCrossing {
    bool crosses = false;
    double t1 = -1.0;
    double t2 = -1.0;
  };

  [[nodiscard]] static CircleCrossing FindCircleCrossing(const Point2D& p0, const Point2D& p1,
                                                         const detail::Vec2& center,
                                                         double radius) noexcept {
    const detail::Vec2 along = detail::Vec2(p1) - detail::Vec2(p0);
    const detail::Vec2 from_center = detail::Vec2(p0) - center;

    // |p0 + t*along - center| = radius is a quadratic equation in t: a*t^2 + b*t + c = 0
    const double a = along.LengthSq();
    if (a < 1e-9) return {};
    const double b = 2.0 * along.Dot(from_center);
    const double c = from_center.LengthSq() - radius * radius;
    const double discriminant = b * b - 4.0 * a * c;
    if (discriminant < 0.0) return {};  // The line misses the circle

    const double root = std::sqrt(discriminant);
    return {true, (-b - root) / (2.0 * a), (-b + root) / (2.0 * a)};
  }

  // The point t of the way from p0 to p1.
  [[nodiscard]] static Point2D LerpPoint(const Point2D& p0, const Point2D& p1, double t) noexcept {
    return Point2D(p0.x + t * (p1.x - p0.x), p0.y + t * (p1.y - p0.y));
  }

  // Adds from-to to a run, unless it is too short to matter.
  static void AddSegment(std::vector<Segment1D>& run, const Point2D& from, const Point2D& to,
                         float width) {
    if ((detail::Vec2(to) - detail::Vec2(from)).LengthSq() > 1e-8) {
      run.push_back(Segment1D{from, to, width});
    }
  }

  // Ends the current run: stores it if it holds anything, and starts an empty one.
  static void CloseRun(std::vector<std::vector<Segment1D>>& out_runs, std::vector<Segment1D>& run) {
    if (!run.empty()) {
      out_runs.push_back(std::move(run));
      run.clear();
    }
  }

 public:
  // Cuts the circle at (ex, ey) out of a stroke. Returns true if anything was removed.
  //
  // out_sub_strokes is replaced with what is left, in drawing order: one run if the stroke was
  // only trimmed or not touched, more if it was split, none if it was erased whole. With no
  // segments to start with, it returns false and leaves out_sub_strokes as it was.
  static bool SliceSegments(const std::vector<Segment1D>& segments, double ex, double ey,
                            double eraser_radius,
                            std::vector<std::vector<Segment1D>>& out_sub_strokes) {
    if (segments.empty()) return false;

    out_sub_strokes.clear();
    bool modified = false;
    std::vector<Segment1D> run;  // The unbroken piece being collected
    const detail::Vec2 center(ex, ey);

    for (const Segment1D& seg : segments) {
      // The eraser reaches the ink's edge before it reaches the centerline
      const double reach = std::max(0.0, eraser_radius + seg.width * 0.5);
      const bool start_inside = (detail::Vec2(seg.p0) - center).LengthSq() < reach * reach;
      const bool end_inside = (detail::Vec2(seg.p1) - center).LengthSq() < reach * reach;
      const CircleCrossing crossing = FindCircleCrossing(seg.p0, seg.p1, center, reach);

      if (!start_inside && !end_inside) {
        // Both ends are clear, but the middle may still pass through the circle
        const double t_in = crossing.crosses ? std::max(0.0, crossing.t1) : 0.0;
        const double t_out = crossing.crosses ? std::min(1.0, crossing.t2) : 0.0;
        if (crossing.crosses && t_out > t_in + 1e-5) {
          // It does: keep the part before, end the run there, and start again after
          modified = true;
          AddSegment(run, seg.p0, LerpPoint(seg.p0, seg.p1, t_in), seg.width);
          CloseRun(out_sub_strokes, run);
          AddSegment(run, LerpPoint(seg.p0, seg.p1, t_out), seg.p1, seg.width);
        } else {
          run.push_back(seg);  // Untouched
        }
      } else if (!start_inside) {
        // Runs into the circle: keep up to the edge
        modified = true;
        const double t = crossing.crosses ? std::clamp(crossing.t1, 0.0, 1.0) : 0.5;
        AddSegment(run, seg.p0, LerpPoint(seg.p0, seg.p1, t), seg.width);
        CloseRun(out_sub_strokes, run);
      } else if (!end_inside) {
        // Comes out of the circle: keep from the edge on
        modified = true;
        const double t = crossing.crosses ? std::clamp(crossing.t2, 0.0, 1.0) : 0.5;
        AddSegment(run, LerpPoint(seg.p0, seg.p1, t), seg.p1, seg.width);
      } else {
        // Entirely inside: gone
        modified = true;
        CloseRun(out_sub_strokes, run);
      }
    }

    CloseRun(out_sub_strokes, run);
    return modified;
  }
};

}  // namespace Folio

#endif  // FOLIO_CORE_STROKE_COLLISION_HPP_
