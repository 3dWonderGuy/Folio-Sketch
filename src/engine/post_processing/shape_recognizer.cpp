// The shape recognizer's main flow, and the line, circle and ellipse.
//
// THE COMPLETE ORDER, from a drawing to a clean shape:
//
//   ClassifyAndFit                         (bottom of this file: start reading there)
//     STEP A  measure the line: width, length, gap between its ends
//     STEP B  do the ends meet?
//     |
//     +-- no  -> STEP C: hardly longer than end to end? -> Line. Otherwise None.
//     |
//     +-- yes -> ClassifyClosed            (this file)
//                  STEP 1  measure the drawing's size
//                  STEP 2  ResamplePath    64 evenly spaced points
//                  STEP 3  FindCorners     (shape_polygons.cpp)
//                  STEP 4  MatchTemplates  (shape_templates.cpp)
//                          pentagon, star or heart? If yes, DONE.
//                  STEP 5  score the corner shape, if 3 or 4 corners (shape_polygons.cpp)
//                  STEP 6  score a circle or an ellipse
//                  STEP 7  the closest shape wins; if none is close enough, give up
//                  STEP 8  draw the winner cleanly
//
// WORDS USED
//   miss        how far the drawing is from a perfect shape. 0 is exact; smaller is better.
//   limit       the largest miss a shape accepts (set in InkingConfig::shapeSnapping).
//   confidence  1 - miss / limit. 1 is exact, 0 is only just accepted.
//
// For example, a circle with a miss of 0.03 and a limit of 0.12 has a confidence of 0.75.

#include "engine/post_processing/shape_recognizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

#include "core/shape_geometry.hpp"
#include "engine/post_processing/shape_recognizer_parts.hpp"

namespace Folio {

namespace shape_detail {

// Every shape ends here: keep its definition and build the outline to draw from it
void Describe(ShapeRecognitionResult& result, ShapeDefinition shape, float radius) {
  result.shape = std::move(shape);
  result.syntheticPoints = BuildShapeStroke(result.shape, radius);
}

// Straightens an angle that is nearly level, upright or diagonal. With the limit at 6 degrees,
// 43 becomes 45 and 37 stays 37.
float SnapToAxis(float angleRad, const InkingConfig::ShapeSnapping& snap) {
  // Turned off
  if (snap.axisSnapAngleDeg <= 0.01f) return angleRad;
  // 45 degrees, in radians
  constexpr float kEighthTurn = std::numbers::pi_v<float> / 4.0f;
  // The multiple of 45 degrees closest to the angle
  const float snapped = std::round(angleRad / kEighthTurn) * kEighthTurn;
  const float differenceDeg = std::abs(angleRad - snapped) * (180.0f / std::numbers::pi);
  // Use it only if it is close enough
  return differenceDeg <= snap.axisSnapAngleDeg ? snapped : angleRad;
}

}  // namespace shape_detail

namespace {

// STEP 2. The drawing as `count` points evenly spaced along it. A slow pen leaves many points
// close together; without this, those parts would count for more in the fits.
// length is the drawing's length, mm.
std::vector<Point2D> ResamplePath(const std::vector<StrokePoint>& points, float length,
                                  std::size_t count) {
  std::vector<Point2D> out;
  out.reserve(count);
  // The distance between two of the new points
  const double step = static_cast<double>(length) / static_cast<double>(count - 1);
  // The first point is kept as it is
  out.emplace_back(points[0].x, points[0].y);
  // Length of the segments already walked
  double passed = 0.0;
  double next = step;  // How far along the next point belongs
  // Walk the drawing one segment at a time
  for (std::size_t i = 1; i < points.size() && out.size() < count; ++i) {
    const double dx = points[i].x - points[i - 1].x;
    const double dy = points[i].y - points[i - 1].y;
    const double segment = std::hypot(dx, dy);
    // Put down every new point that falls inside this segment
    while (passed + segment >= next && out.size() < count) {
      // How far into the segment, 0 to 1
      const double t = segment > 1e-9 ? (next - passed) / segment : 0.0;
      out.emplace_back(points[i - 1].x + t * dx, points[i - 1].y + t * dy);
      next += step;
    }
    passed += segment;
  }
  // Rounding can leave the list one short: repeat the last point
  while (out.size() < count) out.emplace_back(points.back().x, points.back().y);
  return out;
}

// The middle of the points and how they spread around it. The circle and ellipse fits are both
// worked out from these sums.
struct Spread {
  double meanX = 0.0, meanY = 0.0;
  // Sums over the points of u*u, u*v, v*v and the third powers, where u and v are measured
  // from the middle
  double uu = 0.0, uv = 0.0, vv = 0.0;
  double uuu = 0.0, uvv = 0.0, vvv = 0.0, vuu = 0.0;

  // First the middle, then the sums measured from it
  explicit Spread(const std::vector<Point2D>& points) {
    for (const auto& p : points) {
      meanX += p.x;
      meanY += p.y;
    }
    meanX /= static_cast<double>(points.size());
    meanY /= static_cast<double>(points.size());
    for (const auto& p : points) {
      const double u = p.x - meanX;
      const double v = p.y - meanY;
      const double u2 = u * u;
      const double v2 = v * v;
      uu += u2;
      uv += u * v;
      vv += v2;
      uuu += u2 * u;
      uvv += u * v2;
      vvv += v2 * v;
      vuu += v2 * u;
    }
  }
};

// The circle that fits best, and how badly it misses. The start value of miss is so large that a
// failed fit is never accepted.
struct CircleFit {
  float cx = 0.0f, cy = 0.0f, radius = 0.0f;
  float miss = 1e9f;  // Typical distance from the circle, as a share of its radius
};

// STEP 6, round drawings. The circle that lies closest to the points, found directly with
// formulas (the Kasa least-squares method): no trial and error.
CircleFit FitCircle(const std::vector<Point2D>& points, const Spread& s) {
  CircleFit fit;
  // Zero when the points lie on one straight line: no circle fits them
  const double det = s.uu * s.vv - s.uv * s.uv;
  if (std::abs(det) <= 1e-9) return fit;  // All on one straight line

  // Two equations with two unknowns: uc and vc, the circle's center measured from the middle
  const double rhs1 = 0.5 * (s.uuu + s.uvv);
  const double rhs2 = 0.5 * (s.vvv + s.vuu);
  const double uc = (rhs1 * s.vv - rhs2 * s.uv) / det;
  const double vc = (s.uu * rhs2 - s.uv * rhs1) / det;
  fit.cx = static_cast<float>(s.meanX + uc);
  fit.cy = static_cast<float>(s.meanY + vc);
  // The radius follows from the center and how far the points spread
  fit.radius = static_cast<float>(
      std::sqrt(uc * uc + vc * vc + (s.uu + s.vv) / static_cast<double>(points.size())));

  // The miss: how far each point is from the circle, as one typical value, divided by the
  // radius so that big and small circles are judged alike
  if (fit.radius > 1e-3f) {
    double sumSq = 0.0;
    for (const auto& p : points) {
      const double d = std::hypot(p.x - fit.cx, p.y - fit.cy) - fit.radius;
      sumSq += d * d;
    }
    fit.miss =
        static_cast<float>(std::sqrt(sumSq / static_cast<double>(points.size()))) / fit.radius;
  }
  return fit;
}

// The same for an ellipse.
struct EllipseFit {
  float longRadius = 0.0f, shortRadius = 0.0f;
  float angle = 0.0f;  // Of the long axis, radians
  float miss = 1e9f;   // Typical distance from the ellipse, as a share of its size
};

// STEP 6, oval drawings. The ellipse with the same spread as the points: the direction they
// spread most in gives its angle, and how far they spread gives its two radii.
EllipseFit FitEllipse(const std::vector<Point2D>& points, const Spread& s) {
  const double invN = 1.0 / static_cast<double>(points.size());
  // How much the points vary along x, along y, and together
  const double cxx = s.uu * invN;
  const double cxy = s.uv * invN;
  const double cyy = s.vv * invN;

  // These give the variation along the longest axis and along the one across it
  const double trace = cxx + cyy;
  const double diff = cxx - cyy;
  const double disc = std::hypot(diff, 2.0 * cxy);
  const double largest = 0.5 * (trace + disc);
  const double smallest = std::max(1e-9, 0.5 * (trace - disc));

  EllipseFit fit;
  // Points along an ellipse of radius r have a variance of half r squared
  fit.longRadius = static_cast<float>(std::sqrt(2.0 * largest));
  fit.shortRadius = static_cast<float>(std::sqrt(2.0 * smallest));
  fit.angle = 0.5f * static_cast<float>(std::atan2(2.0 * cxy, diff));

  // The miss: turn each point so the ellipse lies level, then see how far off its edge it is
  if (fit.longRadius > 1e-3f && fit.shortRadius > 1e-3f) {
    const float cosA = std::cos(-fit.angle);
    const float sinA = std::sin(-fit.angle);
    double sumSq = 0.0;
    for (const auto& p : points) {
      const float dx = static_cast<float>(p.x - s.meanX);
      const float dy = static_cast<float>(p.y - s.meanY);
      const float lx = dx * cosA - dy * sinA;
      const float ly = dx * sinA + dy * cosA;
      // 1 on the ellipse, less inside, more outside
      const float out = std::hypot(lx / fit.longRadius, ly / fit.shortRadius);
      const double err = static_cast<double>(out - 1.0f);
      sumSq += err * err;
    }
    fit.miss = static_cast<float>(std::sqrt(sumSq * invN));
  }
  return fit;
}

// The closest shape so far. Confidence runs from 0, just within the limit, to 1, exact.
struct Contest {
  RecognizedShapeType type = RecognizedShapeType::None;
  float confidence = -1.0f;

  // Enter a shape in the contest. It takes part only if its miss is within its limit. On an
  // exact tie the shape entered first, the corner shape, stays.
  void Submit(RecognizedShapeType candidate, float miss, float limit) {
    if (limit <= 1e-4f || miss > limit) return;
    const float score = std::clamp(1.0f - (miss / limit), 0.0f, 1.0f);
    if (score > confidence) {
      type = candidate;
      confidence = score;
    }
  }
};

// The limit for a triangle or four-sided shape, each has its own setting
float CornerShapeLimit(RecognizedShapeType type, const InkingConfig::ShapeSnapping& snap) {
  switch (type) {
    case RecognizedShapeType::Triangle:
      return snap.triangleFitToleranceRatio;
    case RecognizedShapeType::Square:
      return snap.squareFitToleranceRatio;
    case RecognizedShapeType::Rectangle:
      return snap.rectangleFitToleranceRatio;
    default:
      return snap.quadFitToleranceRatio;
  }
}

// A circle is an ellipse with equal width and height
ShapeDefinition Ellipse(double cx, double cy, double width, double height, double angle) {
  ShapeDefinition shape;
  shape.kind = ShapeKind::Ellipse;
  shape.center = {cx, cy};
  shape.width = width;
  shape.height = height;
  shape.rotationRad = angle;
  return shape;
}

// A drawing whose ends meet. closingGap: ends this close count as joined, mm.
// length: of the drawing, mm. radius: half the line width, mm.
void ClassifyClosed(const std::vector<StrokePoint>& points, const InkingConfig::ShapeSnapping& snap,
                    float closingGap, float length, float radius, ShapeRecognitionResult& result) {
  // STEP 1. The size of the drawing: the box around it
  double minX = points[0].x, maxX = points[0].x;
  double minY = points[0].y, maxY = points[0].y;
  for (const auto& p : points) {
    minX = std::min(minX, p.x);
    maxX = std::max(maxX, p.x);
    minY = std::min(minY, p.y);
    maxY = std::max(maxY, p.y);
  }
  // Never zero, so later divisions are safe
  const float width = static_cast<float>(std::max(0.01, maxX - minX));
  const float height = static_cast<float>(std::max(0.01, maxY - minY));

  // STEP 2 and STEP 3. The evenly spaced points, and the corners
  const std::vector<Point2D> samples = ResamplePath(points, length, 64);
  std::vector<StrokePoint> corners =
      shape_detail::FindCorners(points, closingGap, width, height, snap);

  // STEP 4. Pentagon, star, heart. A match here ends the search.
  {
    std::vector<Point2D> stroke, polygon;
    stroke.reserve(points.size());
    for (const auto& p : points) stroke.emplace_back(p.x, p.y);
    for (const auto& p : corners) polygon.emplace_back(p.x, p.y);
    if (shape_detail::MatchTemplates(stroke, polygon, snap, radius, result)) return;
  }

  // From here on, shapes compete and the best score wins
  Contest contest;

  // STEP 5. Triangle or four sides: only if the drawing has that many corners
  if (corners.size() == 3 || corners.size() == 4) {
    const RecognizedShapeType type = corners.size() == 3
                                         ? RecognizedShapeType::Triangle
                                         : shape_detail::ClassifyQuadrilateral(corners, snap);
    contest.Submit(type, shape_detail::PolygonMiss(samples, corners, width, height),
                   CornerShapeLimit(type, snap));
  }

  // STEP 6. Circle or ellipse, never both. If the two radii are nearly equal it is tried only as
  // a circle, so that an ellipse cannot compete against it.
  const Spread spread(samples);
  const CircleFit circle = FitCircle(samples, spread);
  const EllipseFit ellipse = FitEllipse(samples, spread);
  const float unevenness =
      ellipse.longRadius > 1e-4f
          ? std::abs(ellipse.longRadius - ellipse.shortRadius) / ellipse.longRadius
          : 1.0f;
  if (unevenness <= snap.circleAspectTolerance) {
    contest.Submit(RecognizedShapeType::Circle, circle.miss, snap.circleFitToleranceRatio);
  } else {
    contest.Submit(RecognizedShapeType::Ellipse, ellipse.miss, snap.ellipseFitToleranceRatio);
  }

  // STEP 7. The closest shape wins, even by a hair. If nothing was within its limit, the line
  // stays as drawn.
  if (contest.type == RecognizedShapeType::None) return;
  result.type = contest.type;
  result.confidence = contest.confidence;

  // STEP 8. Draw the winner cleanly. An ellipse is also straightened if nearly level.
  if (result.type == RecognizedShapeType::Circle) {
    shape_detail::Describe(
        result, Ellipse(circle.cx, circle.cy, 2.0 * circle.radius, 2.0 * circle.radius, 0.0),
        radius);
  } else if (result.type == RecognizedShapeType::Ellipse) {
    shape_detail::Describe(
        result,
        Ellipse(spread.meanX, spread.meanY, 2.0 * ellipse.longRadius, 2.0 * ellipse.shortRadius,
                shape_detail::SnapToAxis(ellipse.angle, snap)),
        radius);
  } else {
    shape_detail::DescribeFromCorners(result, corners, snap, radius);
  }
}

}  // namespace

// START HERE. See the map at the top of this file.
ShapeRecognitionResult ShapeRecognizer::ClassifyAndFit(const std::vector<StrokePoint>& points,
                                                       const InkingConfig& config) {
  ShapeRecognitionResult result;
  if (points.size() < 2) return result;
  const auto& snap = config.shapeSnapping;

  // STEP A. Measure the line. The clean shape gets the average width of the freehand line.
  float radius = 0.0f;
  for (const auto& p : points) radius += p.r;
  radius /= static_cast<float>(points.size());

  // The length, added up from point to point
  float length = 0.0f;  // Of the line as drawn, mm
  for (std::size_t i = 1; i < points.size(); ++i) {
    length += std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
  }
  // The gap between where the line began and ended
  const StrokePoint& start = points.front();
  const StrokePoint& end = points.back();
  const float endGap = std::hypot(end.x - start.x, end.y - start.y);

  // STEP B. Do the ends meet? Within the set gap, or within a tenth of the length so that large
  // drawings can close too. A very short line is never closed.
  const float closingGap = std::max(snap.loopClosureGapMm, length * 0.10f);
  result.isClosed = endGap <= closingGap && length > snap.loopClosureGapMm * 2.0f;

  if (result.isClosed) {
    ClassifyClosed(points, snap, closingGap, length, radius, result);
    return result;
  }

  // STEP C. An open line can only be straight. It is, if the path the pen took is hardly longer
  // than the distance between its ends. With a limit of 0.02: at most 2% longer.
  if (endGap > 1e-4f) {
    const float excess = (length - endGap) / endGap;
    if (excess <= snap.lineStraightnessRatio) {
      result.type = RecognizedShapeType::Line;
      result.confidence =
          std::clamp(1.0f - (excess / std::max(1e-4f, snap.lineStraightnessRatio)), 0.0f, 1.0f);
      shape_detail::Describe(result, ShapeFromLine({start.x, start.y}, {end.x, end.y}), radius);
    }
  }
  return result;
}

}  // namespace Folio
