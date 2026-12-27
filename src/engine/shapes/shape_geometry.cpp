// Turns a ShapeDefinition into points. A shape is built in three steps:
//
//   1. its corners around (0, 0), from the perfect shape or its own unitPoints
//   2. stretched to its width and height
//   3. turned by its angle and moved to its place

#include "core/shape_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace Folio {
namespace {

constexpr double kPi = std::numbers::pi;

// A point on a circle, counted in full turns from the top
Point2D Polar(double radius, double turns) {
  const double a = 2.0 * kPi * turns - kPi / 2.0;
  return Point2D{radius * std::cos(a), radius * std::sin(a)};
}

// Stretches points so that the box around them runs from -0.5 to 0.5
void FitUnitBox(std::vector<Point2D>& points) {
  Point2D lo{1e18, 1e18}, hi{-1e18, -1e18};
  for (const auto& p : points) {
    lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
    hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
  }
  const double w = std::max(1e-9, hi.x - lo.x), h = std::max(1e-9, hi.y - lo.y);
  for (auto& p : points) p = {(p.x - lo.x) / w - 0.5, (p.y - lo.y) / h - 0.5};
}

// The standard corners of each kind, in the unit box
std::vector<Point2D> UnitCorners(const ShapeDefinition& s) {
  switch (s.kind) {
    case ShapeKind::Rectangle:
    case ShapeKind::Quadrilateral:
      return {{-0.5, -0.5}, {0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}};
    case ShapeKind::Triangle:
      return {{0.0, -0.5}, {0.5, 0.5}, {-0.5, 0.5}};
    case ShapeKind::RightTriangle:
      return {{-0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}};
    case ShapeKind::Parallelogram:
      return {{-0.25, -0.5}, {0.5, -0.5}, {0.25, 0.5}, {-0.5, 0.5}};
    default: {  // Polygon, star and heart are worked out, then fitted to the box
      std::vector<Point2D> corners = PerfectOutline(s.kind, s.sides, s.innerRatio);
      if (!corners.empty()) FitUnitBox(corners);
      return corners;
    }
  }
}

// How many straight pieces a curve of this radius and sweep (radians) needs, so that none is
// further than toleranceMm from the true curve
int ArcSegments(double radius, double sweep, double toleranceMm) {
  const double step =
      2.0 * std::acos(std::clamp(1.0 - toleranceMm / std::max(radius, 1e-6), -1.0, 1.0));
  return static_cast<int>(std::clamp(std::ceil(sweep / std::max(step, 1e-3)), 2.0, 180.0));
}

// An ellipse with half width hw and half height hh
std::vector<Point2D> EllipseEdge(double hw, double hh, double toleranceMm) {
  const int n =
      std::max(16, ArcSegments(std::max(std::abs(hw), std::abs(hh)), 2.0 * kPi, toleranceMm));
  std::vector<Point2D> points;
  for (int i = 0; i < n; ++i) {
    const double a = 2.0 * kPi * i / n;
    points.push_back({hw * std::cos(a), hh * std::sin(a)});
  }
  return points;
}

// A rectangle whose four corners are quarter circles
std::vector<Point2D> RoundedRectangleEdge(double hw, double hh, double cornerRadius,
                                          double toleranceMm) {
  // The corners cannot be rounder than half the shorter side
  const double r = std::clamp(cornerRadius, 0.0, std::min(std::abs(hw), std::abs(hh)));
  const int n = ArcSegments(r, kPi / 2.0, toleranceMm);
  // The centres of the four quarter circles, clockwise from the top right
  const Point2D centres[4] = {
      {hw - r, -hh + r}, {hw - r, hh - r}, {-hw + r, hh - r}, {-hw + r, -hh + r}};
  std::vector<Point2D> points;
  for (int c = 0; c < 4; ++c) {
    for (int i = 0; i <= n; ++i) {
      const double a = kPi / 2.0 * (c - 1 + static_cast<double>(i) / n);
      points.push_back({centres[c].x + r * std::cos(a), centres[c].y + r * std::sin(a)});
    }
  }
  return points;
}

// The edge at its final size, still around (0, 0) and not turned
std::vector<Point2D> LocalEdge(const ShapeDefinition& s, double toleranceMm) {
  const double hw = 0.5 * s.width, hh = 0.5 * s.height;
  if (s.unitPoints.empty()) {
    if (s.kind == ShapeKind::Line) return {{-hw, 0.0}, {hw, 0.0}};
    if (s.kind == ShapeKind::Ellipse) return EllipseEdge(hw, hh, toleranceMm);
    if (s.kind == ShapeKind::RoundedRectangle) {
      return RoundedRectangleEdge(hw, hh, s.cornerRadiusMm, toleranceMm);
    }
  }
  // The shape's own corners if it has them, else the standard ones
  std::vector<Point2D> points;
  for (const auto& p : s.unitPoints.empty() ? UnitCorners(s) : s.unitPoints) {
    points.push_back({p.x * s.width, p.y * s.height});
  }
  return points;
}

}  // namespace

// The shapes that come from a formula. Any other kind gives an empty list.
std::vector<Point2D> PerfectOutline(ShapeKind kind, int sides, double innerRatio) {
  std::vector<Point2D> points;
  sides = std::clamp(sides, 3, 64);
  if (kind == ShapeKind::RegularPolygon) {
    for (int i = 0; i < sides; ++i) {
      points.push_back(Polar(1.0, static_cast<double>(i) / sides));
    }
  } else if (kind == ShapeKind::Star) {
    // Tips and dips in turn
    const double dip = std::clamp(innerRatio, 0.05, 1.0);
    for (int i = 0; i < 2 * sides; ++i) {
      points.push_back(Polar(i % 2 == 0 ? 1.0 : dip, 0.5 * i / sides));
    }
  } else if (kind == ShapeKind::Heart) {
    // A well known heart curve
    for (int i = 0; i < 64; ++i) {
      const double t = 2.0 * kPi * i / 64.0, a = std::sin(t);
      points.push_back({16.0 * a * a * a, -(13.0 * std::cos(t) - 5.0 * std::cos(2 * t) -
                                            2.0 * std::cos(3 * t) - std::cos(4 * t))});
    }
  }
  return points;
}

// Steps 1 and 2 in LocalEdge, then step 3 here.
std::vector<Point2D> BuildOutline(const ShapeDefinition& s, double toleranceMm) {
  std::vector<Point2D> points = LocalEdge(s, std::max(toleranceMm, 1e-3));
  const double cs = std::cos(s.rotationRad), sn = std::sin(s.rotationRad);
  for (auto& p : points) {
    p = {s.center.x + p.x * cs - p.y * sn, s.center.y + p.x * sn + p.y * cs};
  }
  return points;
}

// A closed shape gets its first point again at the end, so that the line meets itself.
std::vector<StrokePoint> BuildShapeStroke(const ShapeDefinition& shape, float radiusMm,
                                          double toleranceMm) {
  const std::vector<Point2D> outline = BuildOutline(shape, toleranceMm);
  std::vector<StrokePoint> points;
  points.reserve(outline.size() + 1);
  for (const auto& p : outline) points.emplace_back(p.x, p.y, radiusMm);
  if (shape.IsClosed() && !points.empty()) points.push_back(points.front());
  return points;
}

// The reverse of BuildOutline: from corners on the page to a definition.
ShapeDefinition ShapeFromPolygon(ShapeKind kind, const std::vector<Point2D>& vertices,
                                 double rotationRad) {
  ShapeDefinition s;
  if (vertices.empty()) return s;
  s.kind = kind;
  s.rotationRad = rotationRad;

  // Turn the corners back, so that the shape stands upright, and find the box around them
  const double cs = std::cos(rotationRad), sn = std::sin(rotationRad);
  Point2D lo{1e18, 1e18}, hi{-1e18, -1e18};
  for (const auto& p : vertices) {
    s.unitPoints.push_back({p.x * cs + p.y * sn, -p.x * sn + p.y * cs});
    const Point2D& q = s.unitPoints.back();
    lo = {std::min(lo.x, q.x), std::min(lo.y, q.y)};
    hi = {std::max(hi.x, q.x), std::max(hi.y, q.y)};
  }
  s.width = std::max(1e-6, hi.x - lo.x);
  s.height = std::max(1e-6, hi.y - lo.y);
  const Point2D mid{0.5 * (lo.x + hi.x), 0.5 * (lo.y + hi.y)};
  s.center = {mid.x * cs - mid.y * sn, mid.x * sn + mid.y * cs};
  // Keep the corners relative to that box
  for (auto& p : s.unitPoints) p = {(p.x - mid.x) / s.width, (p.y - mid.y) / s.height};
  return s;
}

// The empty areas, on the page like the outline.
std::vector<std::vector<Point2D>> BuildHoles(const ShapeDefinition& s) {
  const double cs = std::cos(s.rotationRad), sn = std::sin(s.rotationRad);
  std::vector<std::vector<Point2D>> holes;
  for (const auto& unit : s.unitHoles) {
    auto& hole = holes.emplace_back();
    for (const auto& p : unit) {  // Stretch, turn, move, as for the edge
      const double x = p.x * s.width, y = p.y * s.height;
      hole.push_back({s.center.x + x * cs - y * sn, s.center.y + x * sn + y * cs});
    }
  }
  return holes;
}

// A line is stored by its middle, length and angle, like the other shapes.
ShapeDefinition ShapeFromLine(Point2D a, Point2D b) {
  ShapeDefinition s;
  s.kind = ShapeKind::Line;
  s.center = {0.5 * (a.x + b.x), 0.5 * (a.y + b.y)};
  s.width = std::hypot(b.x - a.x, b.y - a.y);
  s.rotationRad = std::atan2(b.y - a.y, b.x - a.x);
  return s;
}

// The upright box around the turned shape.
void ShapeBounds(const ShapeDefinition& shape, Point2D& outMin, Point2D& outMax) {
  outMin = outMax = shape.center;
  for (const auto& p : BuildOutline(shape)) {
    outMin = {std::min(outMin.x, p.x), std::min(outMin.y, p.y)};
    outMax = {std::max(outMax.x, p.x), std::max(outMax.y, p.y)};
  }
}

}  // namespace Folio
