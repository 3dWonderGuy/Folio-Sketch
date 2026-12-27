// SmoothCurves: a curve through the points of a line (see curve_smoothing.hpp).
//
// At every point the curve runs in a direction between those of the two pieces that meet there,
// closer to that of the shorter piece. Between two points it changes smoothly from one direction
// to the other (a cubic Hermite curve).

#include "engine/post_processing/curve_smoothing.hpp"

#include <algorithm>
#include <cmath>

namespace Folio {
namespace {

// The straight piece from one point to the next
struct Piece {
  Point2D direction;  // 1 long, or 0 if both points are at the same place
  double length = 0.0;
};

Piece PieceBetween(const StrokePoint& a, const StrokePoint& b) {
  const double dx = b.x - a.x, dy = b.y - a.y;
  const double length = std::sqrt(dx * dx + dy * dy);
  if (length < 1e-9) return {};
  return {{dx / length, dy / length}, length};
}

// How the curve passes a point
struct Joint {
  Point2D directionIn;   // Of the curve when it arrives
  Point2D directionOut;  // And when it leaves. The same, except at a corner.
  double turn = 0.0;     // How far the line turns here, radians. 0 at a corner, which stays sharp.
};

Joint JointBetween(const Piece& in, const Piece& out) {
  constexpr double kCornerCosine = 0.5;  // 60 degrees
  const Point2D &a = in.direction, &b = out.direction;
  if (a.x * b.x + a.y * b.y < kCornerCosine) return {a, b, 0.0};

  const double share = in.length / (in.length + out.length);
  const Point2D direction(a.x + (b.x - a.x) * share, a.y + (b.y - a.y) * share);
  // Up to 60 degrees, the distance between the two directions is close to the angle
  const double dx = b.x - a.x, dy = b.y - a.y;
  return {direction, direction, std::sqrt(dx * dx + dy * dy)};
}

// The direction at the open end of a line, where no other piece decides it: the last piece bends as
// evenly as part of a circle. `direction` is that of the curve at the other end of the piece.
Point2D MirrorAcross(const Piece& piece, const Point2D& direction) {
  const Point2D& along = piece.direction;
  const double twice = 2.0 * (direction.x * along.x + direction.y * along.y);
  return {twice * along.x - direction.x, twice * along.y - direction.y};
}

}  // namespace

StrokePoint PointBetween(const StrokePoint& a, const StrokePoint& b, double t) {
  const auto mix = [t](auto from, auto to) {
    return static_cast<decltype(from)>(from + (to - from) * t);
  };
  StrokePoint p;
  p.x = mix(a.x, b.x);
  p.y = mix(a.y, b.y);
  p.r = mix(a.r, b.r);
  p.pressure = mix(a.pressure, b.pressure);
  p.speed = mix(a.speed, b.speed);
  p.tiltX = mix(a.tiltX, b.tiltX);
  p.tiltY = mix(a.tiltY, b.tiltY);
  p.timestampSec = mix(a.timestampSec, b.timestampSec);
  return p;
}

std::vector<StrokePoint> SmoothCurves(std::span<const StrokePoint> points, float maxTurnDeg) {
  if (points.size() < 3 || maxTurnDeg <= 0.0f) return {points.begin(), points.end()};

  constexpr double kDegreesPerRadian = 57.29577951308232;
  constexpr int kMostParts = 32;  // Between two points
  const double partsPerRadian = kDegreesPerRadian / maxTurnDeg;

  std::vector<StrokePoint> out;
  out.reserve(points.size() * 3);
  out.push_back(points.front());

  Piece piece = PieceBetween(points[0], points[1]);
  Joint start;
  for (size_t i = 0; i + 1 < points.size(); ++i) {
    const StrokePoint &a = points[i], &b = points[i + 1];
    const bool isLast = i + 2 == points.size();
    const Piece next = isLast ? piece : PieceBetween(b, points[i + 2]);
    Joint end = JointBetween(piece, next);
    if (i == 0) start = {{}, MirrorAcross(piece, end.directionIn), end.turn};
    if (isLast) end = {MirrorAcross(piece, start.directionOut), {}, start.turn};

    // Half of the turn at each end happens on this side of it
    const double turn = 0.5 * (start.turn + end.turn);
    const int parts = std::clamp(static_cast<int>(std::ceil(turn * partsPerRadian)), 1, kMostParts);
    for (int k = 1; k < parts; ++k) {
      const double t = static_cast<double>(k) / parts;
      const double fromEnd = t * t * (3.0 - 2.0 * t);
      const double fromStart = 1.0 - fromEnd;
      const double leaving = t * (1.0 - t) * (1.0 - t) * piece.length;
      const double arriving = -t * t * (1.0 - t) * piece.length;
      StrokePoint p = PointBetween(a, b, t);
      p.x = fromStart * a.x + fromEnd * b.x + leaving * start.directionOut.x +
            arriving * end.directionIn.x;
      p.y = fromStart * a.y + fromEnd * b.y + leaving * start.directionOut.y +
            arriving * end.directionIn.y;
      out.push_back(p);
    }
    out.push_back(b);
    piece = next;
    start = end;
  }
  return out;
}

}  // namespace Folio
