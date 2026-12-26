// Pentagon, star and heart. Their corners are not enough to tell them apart, so the whole outline
// is compared with a perfect model of each, like laying tracing paper over a picture.
//
// The order, inside MatchTemplates (at the bottom, start reading there):
//
//   1. Templates        build the perfect models, once
//   2. ResampleClosed   turn the drawing into 48 evenly spaced points
//   3. Normalize        move to the middle and give both the same size, so only the shape counts
//   4. Fit              try each model at many angles and keep the best
//   5. Mismatch         the number that says how different two outlines are (0 = identical)
//   6. accept           only if the model is clearly better than "it is just a circle" or
//                       "it is just its corners"
//   7. Place            put the winning model where the drawing was, at its size
//   8. FindStarCorners  an uneven star keeps the corners it was drawn with

#include "engine/post_processing/shape_recognizer_parts.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

#include "core/shape_geometry.hpp"

namespace Folio::shape_detail {
namespace {

constexpr double kPi = std::numbers::pi;  // Angles below are in radians

// An outline moved to the origin, turned, and stretched so both axes spread about equally
struct Outline {
  std::vector<Point2D> points;
  double cx = 0.0, cy = 0.0;  // Where its middle was, mm
  double sx = 1.0, sy = 1.0;  // How far it spread along each axis before stretching, mm
};

// 2. count points, evenly spaced around a closed polygon
std::vector<Point2D> ResampleClosed(const std::vector<Point2D>& v, std::size_t count) {
  // The distance all the way around
  double total = 0.0;
  for (std::size_t i = 0; i < v.size(); ++i) {
    total += std::hypot(v[(i + 1) % v.size()].x - v[i].x, v[(i + 1) % v.size()].y - v[i].y);
  }
  std::vector<Point2D> out;
  out.reserve(count);
  double before = 0.0;  // Length of the edges already passed
  // Walk edge by edge, putting down the points that fall on each
  for (std::size_t i = 0; i < v.size() && out.size() < count; ++i) {
    const Point2D a = v[i], b = v[(i + 1) % v.size()];
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    // How far around the polygon the next point belongs
    const auto next = [&] { return total * static_cast<double>(out.size()) / count; };
    while (out.size() < count && next() <= before + length + 1e-9) {
      const double t = length > 1e-9 ? (next() - before) / length : 0.0;
      out.emplace_back(a.x + t * (b.x - a.x), a.y + t * (b.y - a.y));
    }
    before += length;
  }
  return out;
}

// 3. Removes place and size, so that only the shape is compared: moves the points to the middle,
// turns them by -angle, and stretches x and y to the same spread.
Outline Normalize(const std::vector<Point2D>& points, double angle) {
  Outline o;
  for (const auto& p : points) {
    o.cx += p.x;
    o.cy += p.y;
  }
  o.cx /= static_cast<double>(points.size());
  o.cy /= static_cast<double>(points.size());

  const double c = std::cos(angle), s = std::sin(angle);
  // Turn each point, and add up how far it is from the middle along each axis
  o.points.reserve(points.size());
  double xx = 0.0, yy = 0.0;
  for (const auto& p : points) {
    const double dx = p.x - o.cx, dy = p.y - o.cy;
    o.points.emplace_back(dx * c + dy * s, -dx * s + dy * c);
    xx += o.points.back().x * o.points.back().x;
    yy += o.points.back().y * o.points.back().y;
  }
  // The spread along each axis (never zero), then divide it out
  o.sx = std::max(1e-6, std::sqrt(xx / static_cast<double>(points.size())));
  o.sy = std::max(1e-6, std::sqrt(yy / static_cast<double>(points.size())));
  for (auto& p : o.points) p = Point2D(p.x / o.sx, p.y / o.sy);
  return o;
}

// 5. How different two outlines are: for each point of one, the distance to the nearest point of
// the other, averaged. Done both ways, so that a missing part and an extra part both count.
double Mismatch(const std::vector<Point2D>& a, const std::vector<Point2D>& b) {
  const auto oneWay = [](const std::vector<Point2D>& from, const std::vector<Point2D>& to) {
    double sum = 0.0;
    for (const auto& p : from) {
      double best = 1e18;
      for (const auto& q : to) {
        const double dx = p.x - q.x, dy = p.y - q.y;
        best = std::min(best, dx * dx + dy * dy);
      }
      sum += std::sqrt(best);
    }
    return sum / static_cast<double>(from.size());
  };
  return 0.5 * (oneWay(a, b) + oneWay(b, a));
}

// A model shape: its corners, and its outline ready for comparing
struct Template {
  std::vector<Point2D> vertices;
  Outline outline;
};

// Prepares a model the same way a drawing is prepared
Template MakeTemplate(std::vector<Point2D> vertices) {
  Template t;
  t.outline = Normalize(ResampleClosed(vertices, 64), 0.0);
  t.vertices = std::move(vertices);
  return t;
}

using NamedTemplate = std::pair<RecognizedShapeType, Template>;

// 1. The models, built the first time they are needed and then kept. The circle comes first: it
// is never returned, but a drawing nearly as close to it as to another model is just round.
const std::vector<NamedTemplate>& Templates() {
  static const std::vector<NamedTemplate> kTemplates = [] {
    // The perfect shapes come from core/shape_geometry, the same ones that get drawn
    const std::vector<Point2D> pentagon = PerfectOutline(ShapeKind::RegularPolygon, 5);
    // A star drawn in one line, without the dips: the pentagon's corners, every second one
    std::vector<Point2D> pentagram;
    for (std::size_t i = 0; i < 5; ++i) pentagram.push_back(pentagon[(i * 2) % 5]);
    // A circle is close enough to a polygon of 48 sides
    const std::vector<Point2D> circle = PerfectOutline(ShapeKind::RegularPolygon, 48);

    std::vector<NamedTemplate> all;
    all.emplace_back(RecognizedShapeType::Circle, MakeTemplate(circle));
    all.emplace_back(RecognizedShapeType::Pentagon, MakeTemplate(pentagon));
    all.emplace_back(RecognizedShapeType::Star,
                     MakeTemplate(PerfectOutline(ShapeKind::Star, 5, 0.4)));
    all.emplace_back(RecognizedShapeType::Star, MakeTemplate(pentagram));
    all.emplace_back(RecognizedShapeType::Heart, MakeTemplate(PerfectOutline(ShapeKind::Heart)));
    return all;
  }();
  return kTemplates;
}

// The best a model did against the drawing
struct Match {
  const Template* shape = nullptr;
  double mismatch = 1e9;
  double angle = 0.0;
  Outline stroke;  // The drawing, turned by that angle
};

// 4. The angle at which a model fits the drawing best. keepProportions rejects a fit that needs
// the drawing squashed out of shape.
Match Fit(const std::vector<Point2D>& stroke, const Template& shape, bool keepProportions) {
  Match best;
  // Tries one angle. True if it is the best so far.
  const auto attempt = [&](int deg) {
    const double angle = deg * kPi / 180.0;
    Outline o = Normalize(stroke, angle);
    // 1.0 means the drawing and the model have the same proportions
    const double squash = (o.sx / o.sy) / (shape.outline.sx / shape.outline.sy);
    if (keepProportions && (squash < 0.7 || squash > 1.4)) return false;
    const double m = Mismatch(o.points, shape.outline.points);
    if (m >= best.mismatch) return false;
    best = {&shape, m, angle, std::move(o)};
    return true;
  };
  // First a rough search: every 12 degrees, all the way round
  int centre = 0;
  for (int deg = -180; deg < 180; deg += 12) {
    if (attempt(deg)) centre = deg;
  }
  // Then finer around the best angle: in steps of 4 degrees, then of 2
  for (const int step : {4, 2}) {
    const int from = centre;
    for (const int deg : {from - 2 * step, from - step, from + step, from + 2 * step}) {
      if (attempt(deg)) centre = deg;
    }
  }
  return best;
}

// 7. The model's corners at the drawing's place and size, turned by angle
std::vector<Point2D> Place(const Match& match, double angle) {
  const Outline& t = match.shape->outline;
  // How much bigger the drawing is than the model, averaged over both axes
  const double scale = 0.5 * (match.stroke.sx / t.sx + match.stroke.sy / t.sy);
  const double c = std::cos(angle), s = std::sin(angle);
  std::vector<Point2D> out;
  for (const auto& v : match.shape->vertices) {
    const double x = (v.x - t.cx) * scale, y = (v.y - t.cy) * scale;
    out.emplace_back(match.stroke.cx + x * c - y * s, match.stroke.cy + x * s + y * c);
  }
  return out;
}

// The point between two others that is furthest from the straight line through them. `from` and
// `to` are positions in `points`, which start again after the last.
std::size_t FurthestFromLine(const std::vector<Point2D>& points, std::size_t from, std::size_t to) {
  const std::size_t count = points.size();
  const Point2D a = points[from], b = points[to];
  std::size_t furthest = from;
  double most = -1.0;
  for (std::size_t i = (from + 1) % count; i != to; i = (i + 1) % count) {
    // Twice the area of the triangle with a and b, so the largest is the furthest away
    const double area =
        std::abs((b.x - a.x) * (points[i].y - a.y) - (b.y - a.y) * (points[i].x - a.x));
    if (area > most) {
      most = area;
      furthest = i;
    }
  }
  return furthest;
}

// 8. The corners a star was drawn with, in the order they were drawn: only the five tips if its
// lines cross, otherwise tips and dips in turn. Empty if there are not exactly five tips.
std::vector<Point2D> FindStarCorners(const std::vector<Point2D>& stroke, const Match& match) {
  constexpr std::size_t kCount = 240;
  const std::vector<Point2D> points = ResampleClosed(stroke, kCount);
  if (points.size() != kCount) return {};
  const auto radius = [&](std::size_t i) {
    return std::hypot(points[i].x - match.stroke.cx, points[i].y - match.stroke.cy);
  };

  // A tip is further from the middle than everything near it. Tips are about 48 points apart, so
  // looking 12 points each way finds each only once.
  constexpr std::size_t kNear = 12;
  std::vector<std::size_t> tips;
  for (std::size_t i = 0; i < kCount; ++i) {
    bool isTip = true;
    for (std::size_t k = 1; k <= kNear && isTip; ++k) {
      isTip =
          radius(i) > radius((i + k) % kCount) && radius(i) >= radius((i + kCount - k) % kCount);
    }
    if (isTip) tips.push_back(i);
  }
  if (tips.size() != 5) return {};

  const bool hasDips = match.shape->vertices.size() == 10;
  std::vector<Point2D> corners;
  for (std::size_t i = 0; i < tips.size(); ++i) {
    corners.push_back(points[tips[i]]);
    if (hasDips) corners.push_back(points[FurthestFromLine(points, tips[i], tips[(i + 1) % 5])]);
  }
  return corners;
}

// How far the worst corner is from the nearest one of the perfect star, as a share of its radius
double Unevenness(const std::vector<Point2D>& corners, const std::vector<Point2D>& perfect,
                  const Match& match) {
  double worst = 0.0;
  for (const Point2D& corner : corners) {
    double nearest = 1e18;
    for (const Point2D& p : perfect) {
      nearest = std::min(nearest, std::hypot(corner.x - p.x, corner.y - p.y));
    }
    worst = std::max(worst, nearest);
  }
  double radius = 1e-6;  // Of the perfect star, to its tips
  for (const Point2D& p : perfect) {
    radius = std::max(radius, std::hypot(p.x - match.stroke.cx, p.y - match.stroke.cy));
  }
  return worst / radius;
}

}  // namespace

// START HERE. See the order at the top of this file.
bool MatchTemplates(const std::vector<Point2D>& stroke, const std::vector<Point2D>& polygon,
                    const InkingConfig::ShapeSnapping& snap, float radius,
                    ShapeRecognitionResult& result) {
  const std::vector<NamedTemplate>& templates = Templates();
  const std::vector<Point2D> samples = ResampleClosed(stroke, 48);

  // How well "it is just round" explains the drawing. Squashing is allowed, so this covers
  // ellipses too.
  const double roundMismatch = Fit(samples, templates.front().second, false).mismatch;
  // How well "it is just its corners" explains it, for 3 or 4 corners
  double cornerMismatch = 1e9;
  if (polygon.size() == 3 || polygon.size() == 4) {
    cornerMismatch = Mismatch(Normalize(samples, 0.0).points,
                              Normalize(ResampleClosed(polygon, 64), 0.0).points);
  }

  Match best;
  RecognizedShapeType type = RecognizedShapeType::None;
  float confidence = 0.0f;
  // Try each real model (number 0 is the circle)
  for (std::size_t i = 1; i < templates.size(); ++i) {
    const RecognizedShapeType candidate = templates[i].first;
    // Each kind has its own limit
    const float tolerance = candidate == RecognizedShapeType::Pentagon ? snap.pentagonFitTolerance
                            : candidate == RecognizedShapeType::Star   ? snap.starFitTolerance
                                                                       : snap.heartFitTolerance;
    if (tolerance <= 0.0f) continue;  // Turned off
    // It must be within its limit and better than the models before it
    Match m = Fit(samples, templates[i].second, true);
    if (m.mismatch > tolerance || m.mismatch >= best.mismatch) continue;
    // 6. It also has to be clearly better than the plain explanations: a quarter closer than a
    // circle, and a fifth closer than the corners
    if (m.mismatch > 0.75 * roundMismatch || m.mismatch > 0.8 * cornerMismatch) continue;
    best = std::move(m);
    type = candidate;
    confidence = std::clamp(1.0f - static_cast<float>(best.mismatch) / tolerance, 0.0f, 1.0f);
  }
  if (type == RecognizedShapeType::None) return false;

  // An uneven star stays the way it was drawn, with straight sides
  if (type == RecognizedShapeType::Star) {
    const std::vector<Point2D> corners = FindStarCorners(stroke, best);
    if (!corners.empty() && Unevenness(corners, Place(best, best.angle), best) >
                                static_cast<double>(snap.starEvennessTolerance)) {
      result.type = type;
      result.confidence = confidence;
      Describe(result, ShapeFromPolygon(ShapeKind::Star, corners, best.angle), radius);
      return true;
    }
  }

  // Straighten. A pentagon or star may rest on any of its five sides (every 36 degrees), a heart
  // only stands upright.
  double angle = best.angle;
  const double step = type == RecognizedShapeType::Heart ? 2.0 * kPi : 2.0 * kPi / 10.0;
  const double nearest = std::round(angle / step) * step;
  if (std::abs(angle - nearest) <= snap.axisSnapAngleDeg * kPi / 180.0) angle = nearest;

  result.type = type;
  result.confidence = confidence;
  // Record the clean shape
  const ShapeKind kind = type == RecognizedShapeType::Pentagon ? ShapeKind::RegularPolygon
                         : type == RecognizedShapeType::Star   ? ShapeKind::Star
                                                               : ShapeKind::Heart;
  Describe(result, ShapeFromPolygon(kind, Place(best, angle), angle), radius);
  return true;
}

}  // namespace Folio::shape_detail
