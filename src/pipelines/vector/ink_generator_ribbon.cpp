// Outlines of unbroken lines (InkGenerator::BuildSolidRibbon).
//
// Picture the stroke as straight pieces with a bit of the round pen tip at every bend and at both
// ends. The outline goes around all of those in the same direction, so where they overlap they only
// add up. With the non-zero rule, which fills everything the outline goes around at least once, no
// ink can be lost: not in the loop of an "e", not in a sharp corner, not where a line turns back.
//
// The inside of a bend is the only place that needs care, because the edges cross there. If there
// is room they meet in one point. If not, the edge runs through the centerline: that adds no area,
// so nothing is cut away.

#include "pipelines/vector/ink_generator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "core/damaged_points.hpp"
#include "pipelines/vector/ink_pen_tip.hpp"

namespace Folio {
using namespace Folio::InkInternal;

namespace {

constexpr double kPi = std::numbers::pi;

// The straight piece between two neighbouring points
struct Piece {
  double length = 0.0;  // mm
  double angle = 0.0;   // Direction of travel
  // Where the stroke gets thinner, its edges lean inwards. This is by how much; negative where it
  // gets wider.
  double lean = 0.0;

  // The direction from the centerline to each edge
  [[nodiscard]] double LeftAngle() const { return angle - kPi / 2 + lean; }
  [[nodiscard]] double RightAngle() const { return angle + kPi / 2 - lean; }
};

Piece MakePiece(const StrokePoint& from, const StrokePoint& to, CapType tip) {
  Piece piece;
  piece.length = std::hypot(to.x - from.x, to.y - from.y);
  piece.angle = std::atan2(to.y - from.y, to.x - from.x);
  if (tip == CapType::Round) {
    piece.lean = std::asin(std::clamp((from.r - to.r) / piece.length, -1.0, 1.0));
  }
  return piece;
}

// True when the dot at `inner` lies completely inside the dot at `outer`, or they are the same spot
bool IsHidden(const StrokePoint& inner, const StrokePoint& outer, CapType tip) {
  constexpr double kSameSpotMm = 0.001;
  const double extraRadius = tip == CapType::Round ? std::max(0.0, double(outer.r) - inner.r) : 0.0;
  return std::hypot(inner.x - outer.x, inner.y - outer.y) <= extraRadius + kSameSpotMm;
}

// Leaves out the points that cannot be seen: damaged ones, and dots inside a neighbouring dot, such
// as the first light touch before the pen presses down. What remains always has a direction from
// one point to the next.
std::vector<StrokePoint> KeepVisiblePoints(const std::vector<StrokePoint>& points, CapType tip,
                                           bool isRing) {
  std::vector<StrokePoint> kept;
  kept.reserve(points.size());
  for (StrokePoint p : points) {
    if (!IsUsable(p)) continue;
    p.r = std::max(0.0f, p.r);
    if (!kept.empty() && IsHidden(p, kept.back(), tip)) continue;
    while (!kept.empty() && IsHidden(kept.back(), p, tip)) kept.pop_back();
    kept.push_back(p);
  }
  // In a ring the last point is also next to the first
  while (isRing && kept.size() > 1) {
    if (IsHidden(kept.back(), kept.front(), tip)) {
      kept.pop_back();
    } else if (IsHidden(kept.front(), kept.back(), tip)) {
      kept.erase(kept.begin());
    } else {
      break;
    }
  }
  return kept;
}

// Adds one edge around the bend at `center`. The edge arrives in direction fromAngle and leaves
// `sweep` further round. isOutside says which side of the bend this edge is on. room is how much
// edge there is on both sides of the bend to shorten, mm.
void AddBendEdge(std::vector<Point2D>& edge, const StrokePoint& center, CapType tip,
                 double fromAngle, double sweep, bool isOutside, double room, double toleranceMm) {
  const double half = std::abs(sweep) * 0.5;

  // A bend so slight that one point halfway is as good as an arc. Most bends are like this.
  if (isOutside && tip == CapType::Round && center.r * (1.0 - std::cos(half)) <= toleranceMm) {
    AddEdgePoint(edge, TipEdgeAt(center, tip, fromAngle + sweep * 0.5));
    return;
  }

  // The outside: the pen tip shows between the two pieces
  if (isOutside) {
    FollowTip(edge, center, tip, fromAngle, sweep, toleranceMm);
    return;
  }

  // The inside, with room: the two edges meet in one point
  if (tip == CapType::Round && half < kPi / 2 && center.r * std::tan(half) <= room) {
    StrokePoint reach = center;
    reach.r = static_cast<float>(center.r / std::cos(half));
    AddEdgePoint(edge, TipEdgeAt(reach, tip, fromAngle + sweep * 0.5));
    return;
  }

  // The inside, too tight: through the centerline
  const Point2D arrive = TipEdgeAt(center, tip, fromAngle);
  const Point2D leave = TipEdgeAt(center, tip, fromAngle + sweep);
  AddEdgePoint(edge, arrive);
  if (arrive.x != leave.x || arrive.y != leave.y) {
    AddEdgePoint(edge, {center.x, center.y});
    AddEdgePoint(edge, leave);
  }
}

// Adds both edges around the bend between two pieces
void AddBend(std::vector<Point2D>& left, std::vector<Point2D>& right, const StrokePoint& center,
             const Piece& in, const Piece& out, CapType tip, double toleranceMm) {
  // From -half a circle to +half a circle. Positive turns right on screen, which puts the left
  // edge on the outside.
  const double turn = std::remainder(out.angle - in.angle, 2.0 * kPi);
  // A change in width turns the edges too, one each way. So at a sudden bump both edges can be on
  // the outside.
  const double leftSweep = turn + out.lean - in.lean;
  const double rightSweep = turn - out.lean + in.lean;

  // Each bend may use half of a piece; the bend at the other end gets the rest
  const double room =
      0.5 * std::min(in.length * std::cos(in.lean), out.length * std::cos(out.lean));

  AddBendEdge(left, center, tip, in.LeftAngle(), leftSweep, leftSweep > 0.0, room, toleranceMm);
  AddBendEdge(right, center, tip, in.RightAngle(), rightSweep, rightSweep < 0.0, room, toleranceMm);
}

void AddLoop(InkPath& path, const std::vector<Point2D>& points) {
  if (points.empty()) return;
  path.moveTo(points[0].x, points[0].y);
  for (size_t i = 1; i < points.size(); ++i) path.lineTo(points[i].x, points[i].y);
  path.close();
}

}  // namespace

InkPath InkGenerator::BuildSolidRibbon(const std::vector<StrokePoint>& pts, CapType capType,
                                       bool isClosedPolygon, double toleranceMm) {
  const std::vector<StrokePoint> points = KeepVisiblePoints(pts, capType, isClosedPolygon);
  const size_t n = points.size();
  if (n == 0) return {};
  if (n == 1) return TraceTap(points[0], capType);

  // 1. The pieces. A ring has one more, from the last point back to the first.
  const size_t pieceCount = isClosedPolygon ? n : n - 1;
  std::vector<Piece> pieces(pieceCount);
  for (size_t i = 0; i < pieceCount; ++i)
    pieces[i] = MakePiece(points[i], points[(i + 1) % n], capType);

  std::vector<Point2D> left, right;
  left.reserve(n * 2);
  right.reserve(n * 2);
  InkPath path;

  // 2a. A ring is nothing but bends. Its two edges are separate loops in opposite directions,
  // which leaves the middle empty.
  if (isClosedPolygon) {
    for (size_t i = 0; i < n; ++i) {
      AddBend(left, right, points[i], pieces[(i + n - 1) % n], pieces[i], capType, toleranceMm);
    }
    std::reverse(right.begin(), right.end());
    AddLoop(path, left);
    AddLoop(path, right);
    return path;
  }

  // 2b. A stroke with two ends: the edges from the first point, around every bend, to the last
  const Piece& first = pieces.front();
  const Piece& last = pieces.back();
  AddEdgePoint(left, TipEdgeAt(points.front(), capType, first.LeftAngle()));
  AddEdgePoint(right, TipEdgeAt(points.front(), capType, first.RightAngle()));
  for (size_t i = 1; i + 1 < n; ++i) {
    AddBend(left, right, points[i], pieces[i - 1], pieces[i], capType, toleranceMm);
  }
  AddEdgePoint(right, TipEdgeAt(points.back(), capType, last.RightAngle()));

  // 3. One loop: along the left edge, around the end, back along the right edge, around the start
  std::vector<Point2D>& outline = left;
  FollowTip(outline, points.back(), capType, last.LeftAngle(), kPi - 2.0 * last.lean, toleranceMm);
  for (size_t i = right.size(); i-- > 0;) AddEdgePoint(outline, right[i]);
  FollowTip(outline, points.front(), capType, first.RightAngle(), kPi + 2.0 * first.lean,
            toleranceMm);
  AddLoop(path, outline);
  return path;
}

}  // namespace Folio
