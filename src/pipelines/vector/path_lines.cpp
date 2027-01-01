// From an InkPath to points, see path_lines.hpp.

#include "pipelines/vector/path_lines.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace Folio {
namespace {

Point2D ToPoint(const PathPoint& p) { return {p.x, p.y}; }

bool IsSame(Point2D a, Point2D b) { return a.x == b.x && a.y == b.y; }

void AddPoint(std::vector<Point2D>& line, Point2D p) {
  if (line.empty() || !IsSame(line.back(), p)) line.push_back(p);
}

// Adds the curve from `a` to `d` with control points `b` and `c`, without `a`.
void AddCurve(std::vector<Point2D>& line, Point2D a, Point2D b, Point2D c, Point2D d,
              double toleranceMm) {
  // A straight piece misses a curve by at most this much / parts^2
  const double bend = std::max(std::hypot(a.x - 2.0 * b.x + c.x, a.y - 2.0 * b.y + c.y),
                               std::hypot(b.x - 2.0 * c.x + d.x, b.y - 2.0 * c.y + d.y));
  constexpr double kMostParts = 2000.0;
  const int parts =
      static_cast<int>(std::clamp(std::ceil(std::sqrt(0.75 * bend / toleranceMm)), 1.0, kMostParts));
  for (int i = 1; i < parts; ++i) {
    const double t = static_cast<double>(i) / parts, s = 1.0 - t;
    const double wa = s * s * s, wb = 3.0 * s * s * t, wc = 3.0 * s * t * t, wd = t * t * t;
    AddPoint(line, {wa * a.x + wb * b.x + wc * c.x + wd * d.x,
                    wa * a.y + wb * b.y + wc * c.y + wd * d.y});
  }
  AddPoint(line, d);
}

// Twice the area, above 0 if it goes round clockwise on the screen. Only the sign matters here.
double SignedArea(const std::vector<Point2D>& loop) {
  double area = 0.0;
  for (size_t i = 0, before = loop.size() - 1; i < loop.size(); before = i++) {
    area += loop[before].x * loop[i].y - loop[i].x * loop[before].y;
  }
  return area;
}

bool Contains(const std::vector<Point2D>& loop, Point2D p) {
  bool isInside = false;
  for (size_t i = 0, before = loop.size() - 1; i < loop.size(); before = i++) {
    const Point2D &a = loop[before], &b = loop[i];
    if ((a.y > p.y) != (b.y > p.y) && p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y)) {
      isInside = !isInside;
    }
  }
  return isInside;
}

}  // namespace

std::vector<std::vector<Point2D>> SplitIntoLines(const InkPath& path, double toleranceMm) {
  toleranceMm = std::max(toleranceMm, 1e-4);
  const std::vector<PathPoint>& points = path.points();
  std::vector<std::vector<Point2D>> lines;
  std::vector<Point2D> line;
  Point2D start, at;
  bool isDrawn = false;  // False while there was only a move
  const auto finish = [&] {
    if (isDrawn) lines.push_back(line);
    line.clear();
    isDrawn = false;
  };

  size_t next = 0;
  for (const PathVerb verb : path.verbs()) {
    if (verb == PathVerb::MoveTo) {
      finish();
      start = at = ToPoint(points[next++]);
      continue;
    }
    AddPoint(line, at);  // Also after a close, when the next line starts at the same place
    isDrawn = true;
    if (verb == PathVerb::LineTo) {
      at = ToPoint(points[next++]);
      AddPoint(line, at);
    } else if (verb == PathVerb::CubicTo) {
      const Point2D end = ToPoint(points[next + 2]);
      AddCurve(line, at, ToPoint(points[next]), ToPoint(points[next + 1]), end, toleranceMm);
      at = end;
      next += 3;
    } else {
      AddPoint(line, start);
      at = start;
      finish();
    }
  }
  finish();
  return lines;
}

std::vector<ShapeDefinition> FindFilledShapes(const InkPath& path, double toleranceMm) {
  struct Loop {
    std::vector<Point2D> points;
    double area = 0.0;  // Signed
    int outside = 0;    // How often the loops around this one go round it: 0 is not filled
    bool isEdge = false;
    bool isHole = false;
  };
  std::vector<Loop> loops;
  for (std::vector<Point2D>& line : SplitIntoLines(path, toleranceMm)) {
    if (line.size() > 1 && IsSame(line.front(), line.back())) line.pop_back();
    if (line.size() < 3) continue;
    const double area = SignedArea(line);
    if (area != 0.0) loops.push_back({std::move(line), area});
  }

  // A loop is an edge of the filled area only if one side of it is filled and the other is not
  for (Loop& loop : loops) {
    for (const Loop& other : loops) {
      if (&other != &loop && std::abs(other.area) > std::abs(loop.area) &&
          Contains(other.points, loop.points.front())) {
        loop.outside += other.area > 0.0 ? 1 : -1;
      }
    }
    const int inside = loop.outside + (loop.area > 0.0 ? 1 : -1);
    loop.isEdge = loop.outside == 0;  // Then the inside is always filled
    loop.isHole = loop.outside != 0 && inside == 0;
  }

  std::vector<ShapeDefinition> shapes;
  std::vector<const Loop*> edges;
  for (const Loop& loop : loops) {
    if (!loop.isEdge) continue;
    shapes.push_back(ShapeFromPolygon(ShapeKind::Custom, loop.points));
    edges.push_back(&loop);
  }
  for (const Loop& hole : loops) {
    if (!hole.isHole) continue;
    // It belongs to the smallest area around it
    size_t owner = edges.size();
    for (size_t i = 0; i < edges.size(); ++i) {
      if (std::abs(edges[i]->area) > std::abs(hole.area) &&
          Contains(edges[i]->points, hole.points.front()) &&
          (owner == edges.size() || std::abs(edges[i]->area) < std::abs(edges[owner]->area))) {
        owner = i;
      }
    }
    if (owner == edges.size()) continue;
    ShapeDefinition& shape = shapes[owner];
    std::vector<Point2D>& unit = shape.unitHoles.emplace_back();
    for (const Point2D& p : hole.points) {
      unit.push_back(
          {(p.x - shape.center.x) / shape.width, (p.y - shape.center.y) / shape.height});
    }
  }
  return shapes;
}

}  // namespace Folio
