// Triangles and four-sided shapes, recognized by their corners. The recognizer calls these in
// order:
//
//   1. FindCorners            which points of the drawing are its corners?
//   2. ClassifyQuadrilateral  with 4 corners: square, rectangle, parallelogram or any four sides?
//                             (3 corners need no question: it is a triangle)
//   3. PolygonMiss            how far is the drawing from that polygon? This gives its score.
//   4. DescribeFromCorners    only if it won: tidy the corners and record the clean shape
//
// The functions above FindCorners are helpers for these four.

#include "engine/post_processing/shape_recognizer_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

#include "core/shape_geometry.hpp"
#include "engine/post_processing/stroke_post_processor.hpp"

namespace Folio::shape_detail {
namespace {

constexpr double kPi = std::numbers::pi;

// The angle inside a corner, in degrees, from the points before and after it. A square's
// corners are 90; a point on a straight side is 180. Negative if either edge has no length.
float CornerAngleDeg(const StrokePoint& previous, const StrokePoint& corner,
                     const StrokePoint& next) {
  // The two edges, both pointing away from the corner
  const double ax = previous.x - corner.x, ay = previous.y - corner.y;
  const double bx = next.x - corner.x, by = next.y - corner.y;
  const double la = std::hypot(ax, ay), lb = std::hypot(bx, by);
  if (la <= 1e-4 || lb <= 1e-4) return -1.0f;
  // The dot product of the two edges gives the cosine of the angle between them
  const double cosTheta = std::clamp((ax * bx + ay * by) / (la * lb), -1.0, 1.0);
  return static_cast<float>(std::acos(cosTheta) * 180.0 / kPi);
}

// The four sides of a four-cornered shape, side i running from corner i to the next.
// Sides 0 and 2 face each other, and so do sides 1 and 3.
struct Sides {
  double dx[4], dy[4];
  float length[4];

  // Work out each side's direction (dx, dy) and length
  explicit Sides(const std::vector<StrokePoint>& corners) {
    for (std::size_t i = 0; i < 4; ++i) {
      const StrokePoint& a = corners[i];
      const StrokePoint& b = corners[(i + 1) % 4];
      dx[i] = b.x - a.x;
      dy[i] = b.y - a.y;
      length[i] = static_cast<float>(std::hypot(dx[i], dy[i]));
    }
  }

  // Cosine of the angle between two opposite sides: 1 means parallel. Going around the shape,
  // opposite sides point opposite ways, hence the minus.
  [[nodiscard]] double Cosine(std::size_t i, std::size_t j) const {
    const double dot = -(dx[i] * dx[j] + dy[i] * dy[j]);
    return std::clamp(dot / (length[i] * length[j]), -1.0, 1.0);
  }

  // The shorter of two sides as a share of the longer
  [[nodiscard]] float Ratio(std::size_t i, std::size_t j) const {
    return std::min(length[i], length[j]) / std::max(length[i], length[j]);
  }

  // False for a side too short to have a direction
  [[nodiscard]] bool HasLength(std::size_t i, std::size_t j) const {
    return length[i] >= 1e-4f && length[j] >= 1e-4f;
  }

  // Opposite sides that are parallel but clearly unequal, as in a trapezoid
  [[nodiscard]] bool IsTrapezoidPair(std::size_t i, std::size_t j) const {
    if (!HasLength(i, j)) return false;
    const float angleDeg = static_cast<float>(std::acos(Cosine(i, j)) * 180.0 / kPi);
    return angleDeg <= 12.0f && Ratio(i, j) < 0.75f;
  }

  // Opposite sides that are parallel and about as long, as in a parallelogram
  [[nodiscard]] bool IsParallelPair(std::size_t i, std::size_t j) const {
    if (!HasLength(i, j)) return false;
    return std::acos(Cosine(i, j)) * 180.0 / kPi <= 14.0 && Ratio(i, j) >= 0.75f;
  }
};

// Makes a nearly right triangle exactly right: the corner nearest 90 degrees moves onto the
// circle whose diameter is the opposite side, where every corner is a right angle.
// False if no corner is near enough to 90.
bool SnapRightTriangle(std::vector<StrokePoint>& v, const InkingConfig::ShapeSnapping& snap) {
  // Find the corner closest to 90 degrees
  std::size_t corner = 0;
  double bestDeviation = 1e9;
  for (std::size_t i = 0; i < 3; ++i) {
    const auto &a = v[(i + 2) % 3], &b = v[i], &c = v[(i + 1) % 3];
    const double ax = a.x - b.x, ay = a.y - b.y, cx = c.x - b.x, cy = c.y - b.y;
    const double cosine =
        (ax * cx + ay * cy) / std::max(1e-9, std::hypot(ax, ay) * std::hypot(cx, cy));
    const double deg = std::acos(std::clamp(cosine, -1.0, 1.0)) * 180.0 / kPi;
    if (std::abs(deg - 90.0) < bestDeviation) {
      bestDeviation = std::abs(deg - 90.0);
      corner = i;
    }
  }
  if (bestDeviation > snap.rightTriangleToleranceDeg) return false;

  // r is that corner; a and c are the ends of the opposite side
  StrokePoint& r = v[corner];
  StrokePoint &a = v[(corner + 2) % 3], &c = v[(corner + 1) % 3];
  // The circle: its middle and radius come from the side a-c
  const double mx = 0.5 * (a.x + c.x), my = 0.5 * (a.y + c.y);
  const double half = 0.5 * std::hypot(c.x - a.x, c.y - a.y);
  const double d = std::max(1e-9, std::hypot(r.x - mx, r.y - my));
  // Slide the corner straight toward or away from the middle until it is on the circle
  r.x = mx + (r.x - mx) / d * half;
  r.y = my + (r.y - my) / d * half;

  // Turn the whole triangle so that the sides of the right angle sit level and upright
  const double leg = std::atan2(a.y - r.y, a.x - r.x);
  const double turn = std::round(leg / (kPi / 4.0)) * (kPi / 4.0) - leg;
  if (std::abs(turn) <= snap.axisSnapAngleDeg * kPi / 180.0) {
    for (StrokePoint* p : {&a, &c}) {
      const double dx = p->x - r.x, dy = p->y - r.y;
      p->x = r.x + dx * std::cos(turn) - dy * std::sin(turn);
      p->y = r.y + dx * std::sin(turn) + dy * std::cos(turn);
    }
  }
  return true;
}

// Records a shape given by its corners. Its angle is that of its first side.
void DescribePolygon(ShapeRecognitionResult& result, ShapeKind kind,
                     const std::vector<StrokePoint>& vertices, float radius) {
  std::vector<Point2D> corners;
  for (const auto& v : vertices) corners.push_back({v.x, v.y});
  const double rotation = std::atan2(corners[1].y - corners[0].y, corners[1].x - corners[0].x);
  Describe(result, ShapeFromPolygon(kind, corners, rotation), radius);
}

// A true rectangle or square, at the angle it was drawn
void DescribeRectangle(ShapeRecognitionResult& result, const std::vector<StrokePoint>& v,
                       const InkingConfig::ShapeSnapping& snap, float radius) {
  // Length of side i
  const auto side = [&](int i) {
    return std::hypot(v[(i + 1) % 4].x - v[i].x, v[(i + 1) % 4].y - v[i].y);
  };
  // Opposite sides are averaged
  double width = 0.5 * (side(0) + side(2));
  double height = 0.5 * (side(1) + side(3));
  if (result.type == RecognizedShapeType::Square) width = height = 0.5 * (width + height);

  // The centre is the average of the four corners; the angle is that of the first side
  ShapeDefinition shape;
  shape.kind = ShapeKind::Rectangle;
  shape.center = {0.25 * (v[0].x + v[1].x + v[2].x + v[3].x),
                  0.25 * (v[0].y + v[1].y + v[2].y + v[3].y)};
  shape.width = width;
  shape.height = height;
  shape.rotationRad =
      SnapToAxis(static_cast<float>(std::atan2(v[1].y - v[0].y, v[1].x - v[0].x)), snap);
  Describe(result, shape, radius);
}

// Averaging opposite sides makes each pair exactly parallel and equal
void DescribeParallelogram(ShapeRecognitionResult& result, std::vector<StrokePoint>& v,
                           float radius) {
  const double cx = 0.25 * (v[0].x + v[1].x + v[2].x + v[3].x);
  const double cy = 0.25 * (v[0].y + v[1].y + v[2].y + v[3].y);
  // u runs along one pair of sides, w along the other
  const double ux = 0.5 * ((v[1].x - v[0].x) + (v[2].x - v[3].x));
  const double uy = 0.5 * ((v[1].y - v[0].y) + (v[2].y - v[3].y));
  const double wx = 0.5 * ((v[3].x - v[0].x) + (v[2].x - v[1].x));
  const double wy = 0.5 * ((v[3].y - v[0].y) + (v[2].y - v[1].y));
  // Rebuild the four corners from the centre: half of u and half of w, each way
  const double su[4] = {-0.5, 0.5, 0.5, -0.5}, sw[4] = {-0.5, -0.5, 0.5, 0.5};
  for (int k = 0; k < 4; ++k) {
    v[k].x = cx + su[k] * ux + sw[k] * wx;
    v[k].y = cy + su[k] * uy + sw[k] * wy;
  }
  DescribePolygon(result, ShapeKind::Parallelogram, v, radius);
}

}  // namespace

// 1. Which points of the drawing are corners?
std::vector<StrokePoint> FindCorners(const std::vector<StrokePoint>& points, float closingGap,
                                     float width, float height,
                                     const InkingConfig::ShapeSnapping& snap) {
  // Simplify by distance only (turn limit 180, width limit huge), so that rounded corners and
  // bowed sides do not add corners
  std::vector<StrokePoint> corners = StrokePostProcessor::Simplify(
      points, std::max(1.0f, 0.05f * std::max(width, height)), 180.0f, 10.0f);

  // The end of a closed drawing is its start again: drop one of the two
  if (corners.size() >= 2) {
    const float gap =
        std::hypot(corners.back().x - corners.front().x, corners.back().y - corners.front().y);
    if (gap <= closingGap) corners.pop_back();
  }

  // Drop points where the line turns less than polygonCornerAngleThresholdDeg: they are on a
  // side, not at a corner. One at a time, because removing one changes its neighbours' angles.
  bool pruned = true;
  while (pruned && corners.size() > 3) {
    pruned = false;
    const std::size_t m = corners.size();
    for (std::size_t i = 0; i < m; ++i) {
      const float inside =
          CornerAngleDeg(corners[(i + m - 1) % m], corners[i], corners[(i + 1) % m]);
      if (inside >= 0.0f && (180.0f - inside) < snap.polygonCornerAngleThresholdDeg) {
        corners.erase(corners.begin() + static_cast<std::ptrdiff_t>(i));
        pruned = true;
        break;
      }
    }
  }
  return corners;
}

// 3. How far the drawing is from the polygon: for each drawn point, the distance to the nearest
// side; then one typical value of those (root mean square), divided by the drawing's size.
float PolygonMiss(const std::vector<Point2D>& drawing, const std::vector<StrokePoint>& corners,
                  float width, float height) {
  const std::size_t count = corners.size();
  double sumSq = 0.0;
  for (const auto& p : drawing) {
    double nearestSq = 1e18;  // Squared distance to the closest side
    // Try every side
    for (std::size_t e = 0; e < count; ++e) {
      const StrokePoint& a = corners[e];
      const StrokePoint& b = corners[(e + 1) % count];
      const double ex = b.x - a.x;
      const double ey = b.y - a.y;
      const double lengthSq = ex * ex + ey * ey;
      // t is where the point falls along the side: 0 at one end, 1 at the other
      double t = 0.0;
      if (lengthSq > 1e-9)
        t = std::clamp(((p.x - a.x) * ex + (p.y - a.y) * ey) / lengthSq, 0.0, 1.0);
      const double dx = p.x - (a.x + t * ex);
      const double dy = p.y - (a.y + t * ey);
      nearestSq = std::min(nearestSq, dx * dx + dy * dy);
    }
    sumSq += nearestSq;
  }
  const float size = std::max(0.1f, 0.5f * (width + height));
  return static_cast<float>(std::sqrt(sumSq / static_cast<double>(drawing.size()))) / size;
}

// 2. Which four-sided shape? Tried from the most regular down: square, rectangle,
// parallelogram, and otherwise any four sides.
RecognizedShapeType ClassifyQuadrilateral(const std::vector<StrokePoint>& corners,
                                          const InkingConfig::ShapeSnapping& snap) {
  const Sides sides(corners);

  // Are all four sides about equal? This separates a square from a rectangle.
  float shortest = 1e9f, longest = 0.0f;
  for (const float length : sides.length) {
    shortest = std::min(shortest, length);
    longest = std::max(longest, length);
  }
  const float unevenness = longest > 1e-4f ? (longest - shortest) / longest : 1.0f;
  const bool equalSides = unevenness <= snap.circleAspectTolerance;

  // Are all four corners near 90 degrees?
  float worstCornerDeg = 0.0f;  // How far the corners are from 90 degrees, at worst
  for (std::size_t i = 0; i < 4; ++i) {
    const float deg = CornerAngleDeg(corners[(i + 3) % 4], corners[i], corners[(i + 1) % 4]);
    if (deg >= 0.0f) worstCornerDeg = std::max(worstCornerDeg, std::abs(deg - 90.0f));
  }
  const bool rightAngles = worstCornerDeg <= snap.rectAngleToleranceDeg;

  // A trapezoid can have corners near 90 degrees, but it is not a rectangle
  const bool trapezoid = sides.IsTrapezoidPair(0, 2) || sides.IsTrapezoidPair(1, 3);
  if (rightAngles && !trapezoid) {
    return equalSides ? RecognizedShapeType::Square : RecognizedShapeType::Rectangle;
  }
  if (sides.IsParallelPair(0, 2) && sides.IsParallelPair(1, 3)) {
    return RecognizedShapeType::Parallelogram;
  }
  return RecognizedShapeType::Quadrilateral;
}

// 4. Only for the winner: tidy the corners for its type and record the shape
void DescribeFromCorners(ShapeRecognitionResult& result, std::vector<StrokePoint>& corners,
                         const InkingConfig::ShapeSnapping& snap, float radius) {
  if (result.type == RecognizedShapeType::Square || result.type == RecognizedShapeType::Rectangle) {
    DescribeRectangle(result, corners, snap, radius);
    return;
  }
  if (result.type == RecognizedShapeType::Parallelogram) {
    DescribeParallelogram(result, corners, radius);
    return;
  }
  // What is left is a triangle or an irregular four-sided shape
  ShapeKind kind =
      result.type == RecognizedShapeType::Triangle ? ShapeKind::Triangle : ShapeKind::Quadrilateral;
  if (result.type == RecognizedShapeType::Triangle && SnapRightTriangle(corners, snap)) {
    result.type = RecognizedShapeType::RightTriangle;
    kind = ShapeKind::RightTriangle;
  }
  DescribePolygon(result, kind, corners, radius);
}

}  // namespace Folio::shape_detail
