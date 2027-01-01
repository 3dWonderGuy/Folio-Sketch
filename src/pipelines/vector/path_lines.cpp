// From an InkPath to points, see path_lines.hpp.
//
// Finding the edges of filled areas is done by the libtess2 library, as in pipelines/fill.

#include "pipelines/vector/path_lines.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <utility>

#include <tesselator.h>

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
  const double needed = std::ceil(std::sqrt(0.75 * bend / toleranceMm));
  const int parts = static_cast<int>(std::clamp(needed, 1.0, kMostParts));
  for (int i = 1; i < parts; ++i) {
    const double t = static_cast<double>(i) / parts, s = 1.0 - t;
    const double wa = s * s * s, wb = 3.0 * s * s * t, wc = 3.0 * s * t * t, wd = t * t * t;
    AddPoint(line, {wa * a.x + wb * b.x + wc * c.x + wd * d.x,
                    wa * a.y + wb * b.y + wc * c.y + wd * d.y});
  }
  AddPoint(line, d);
}

// Twice the area. The sign tells which way round it goes: libtess2 gives outer edges a plus
// and holes a minus.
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

// The middle of the longest side. Edges may touch at their corners, but a side never lies on
// another.
Point2D MiddleOfLongestSide(const std::vector<Point2D>& loop) {
  Point2D middle;
  double longest = -1.0;
  for (size_t i = 0, before = loop.size() - 1; i < loop.size(); before = i++) {
    const Point2D &a = loop[before], &b = loop[i];
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    if (length <= longest) continue;
    longest = length;
    middle = {(a.x + b.x) / 2.0, (a.y + b.y) / 2.0};
  }
  return middle;
}

// Frees a libtess2 object when it goes out of scope
struct TessDeleter {
  void operator()(TESStesselator* tess) const noexcept { tessDeleteTess(tess); }
};
using TessPtr = std::unique_ptr<TESStesselator, TessDeleter>;

// The outer edges and the holes of what the loops fill together, with the non-zero rule. Loops may
// cross, touch or repeat each other.
std::vector<std::vector<Point2D>> FindEdges(const std::vector<std::vector<Point2D>>& loops) {
  if (loops.empty()) return {};
  const TessPtr tess(tessNewTess(nullptr));
  if (!tess) return {};

  // Counted from the first point, because libtess2 uses 32-bit numbers, which are less exact far
  // from 0
  const Point2D origin = loops.front().front();
  std::vector<TESSreal> xy;
  for (const std::vector<Point2D>& loop : loops) {
    xy.clear();
    for (const Point2D& p : loop) {
      xy.push_back(static_cast<TESSreal>(p.x - origin.x));
      xy.push_back(static_cast<TESSreal>(p.y - origin.y));
    }
    tessAddContour(tess.get(), 2, xy.data(), 2 * sizeof(TESSreal), static_cast<int>(loop.size()));
  }
  const TESSreal up[3] = {0.0f, 0.0f, 1.0f};
  if (!tessTesselate(tess.get(), TESS_WINDING_NONZERO, TESS_BOUNDARY_CONTOURS, 3, 2, up)) return {};

  const TESSreal* vertices = tessGetVertices(tess.get());
  const TESSindex* contours = tessGetElements(tess.get());  // First point and number of points
  std::vector<std::vector<Point2D>> edges;
  for (int i = 0; i < tessGetElementCount(tess.get()); ++i) {
    const int first = contours[2 * i], count = contours[2 * i + 1];
    if (count < 3) continue;
    std::vector<Point2D>& edge = edges.emplace_back();
    for (int k = first; k < first + count; ++k) {
      edge.push_back({origin.x + vertices[2 * k], origin.y + vertices[2 * k + 1]});
    }
  }
  return edges;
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
  std::vector<std::vector<Point2D>> loops = SplitIntoLines(path, toleranceMm);
  std::erase_if(loops, [](const std::vector<Point2D>& loop) { return loop.size() < 3; });

  struct Area {
    std::vector<Point2D> edge;
    double size = 0.0;
  };
  std::vector<Area> areas;
  std::vector<std::vector<Point2D>> holes;
  for (std::vector<Point2D>& edge : FindEdges(loops)) {
    const double size = SignedArea(edge);
    if (size > 0.0) areas.push_back({std::move(edge), size});
    else if (size < 0.0) holes.push_back(std::move(edge));
  }

  std::vector<ShapeDefinition> shapes;
  for (const Area& area : areas) {
    shapes.push_back(ShapeFromPolygon(ShapeKind::Custom, area.edge));
  }
  for (const std::vector<Point2D>& hole : holes) {
    // It belongs to the smallest area around it
    const Point2D inHole = MiddleOfLongestSide(hole);
    size_t owner = areas.size();
    for (size_t i = 0; i < areas.size(); ++i) {
      const bool isSmaller = owner == areas.size() || areas[i].size < areas[owner].size;
      if (isSmaller && Contains(areas[i].edge, inHole)) owner = i;
    }
    if (owner == areas.size()) continue;
    ShapeDefinition& shape = shapes[owner];
    std::vector<Point2D>& unit = shape.unitHoles.emplace_back();
    for (const Point2D& p : hole) {
      unit.push_back(
          {(p.x - shape.center.x) / shape.width, (p.y - shape.center.y) / shape.height});
    }
  }
  return shapes;
}

}  // namespace Folio
