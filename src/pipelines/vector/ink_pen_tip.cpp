// The pen tip (see ink_pen_tip.hpp), and the outline of a single tap.

#include "pipelines/vector/ink_pen_tip.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Folio {
namespace InkInternal {
namespace {

// Which corner sticks out farthest in this direction
int FarthestCorner(const std::array<Point2D, 4>& corners, double angle) {
  const double dirX = std::cos(angle);
  const double dirY = std::sin(angle);
  int best = 0;
  for (int i = 1; i < 4; ++i) {
    if (corners[i].x * dirX + corners[i].y * dirY >
        corners[best].x * dirX + corners[best].y * dirY) {
      best = i;
    }
  }
  return best;
}

}  // namespace

std::array<Point2D, 4> GetTipCorners(CapType tip, double r) {
  if (tip == CapType::Chisel) {
    // Calligraphy: a thin blade slanted at 45 degrees, so a line along the blade is hair-thin
    // and a line across it is thick
    const double along = r * 1.3 * std::numbers::sqrt2 * 0.5;  // Half its length, in x and in y
    const double across = along * 0.1;                         // Half its thickness
    return {{{-along - across, along - across},
             {along - across, -along - across},
             {along + across, -along + across},
             {-along + across, along + across}}};
  }
  // Highlighter: about three times as tall as wide, so lines across are thick and lines down are
  // thin
  const double halfWidth = r * 0.45;
  const double halfHeight = r * 1.3;
  return {{{-halfWidth, -halfHeight},
           {halfWidth, -halfHeight},
           {halfWidth, halfHeight},
           {-halfWidth, halfHeight}}};
}

void AddEdgePoint(std::vector<Point2D>& edge, Point2D point) {
  if (edge.empty() || std::hypot(point.x - edge.back().x, point.y - edge.back().y) > 1e-5) {
    edge.push_back(point);
  }
}

Point2D TipEdgeAt(const StrokePoint& center, CapType tip, double angle) {
  if (tip == CapType::Round) {
    return {center.x + std::cos(angle) * center.r, center.y + std::sin(angle) * center.r};
  }
  const auto corners = GetTipCorners(tip, center.r);
  const Point2D corner = corners[FarthestCorner(corners, angle)];
  return {center.x + corner.x, center.y + corner.y};
}

void FollowTip(std::vector<Point2D>& edge, const StrokePoint& center, CapType tip, double fromAngle,
               double sweep, double toleranceMm) {
  if (tip == CapType::Round) {
    // A straight piece that covers `step` of a circle strays r * (1 - cos(step / 2)) from it.
    // Solved for the step, and never coarser than an eighth of a circle.
    const double allowed = std::clamp(toleranceMm / std::max(1e-9, double(center.r)), 1e-5, 1.0);
    const double step = std::min(std::numbers::pi / 4.0, 2.0 * std::acos(1.0 - allowed));
    const int pieces = std::max(1, static_cast<int>(std::ceil(std::abs(sweep) / step)));
    for (int i = 0; i <= pieces; ++i) {
      AddEdgePoint(edge, TipEdgeAt(center, tip, fromAngle + sweep * i / pieces));
    }
    return;
  }

  // From corner to corner, until the one that sticks out in the last direction
  const auto corners = GetTipCorners(tip, center.r);
  const int last = FarthestCorner(corners, fromAngle + sweep);
  const int next = sweep >= 0.0 ? 1 : 3;  // 3 forward is 1 back
  for (int i = FarthestCorner(corners, fromAngle);; i = (i + next) % 4) {
    AddEdgePoint(edge, {center.x + corners[i].x, center.y + corners[i].y});
    if (i == last) break;
  }
}

}  // namespace InkInternal

// A tap has no direction, so it is simply the whole pen tip
InkPath InkGenerator::TraceTap(const StrokePoint& pt, CapType capType) {
  InkPath path;
  if (capType == CapType::Round) {
    path.addCircle(pt.x, pt.y, pt.r);
    return path;
  }
  const auto corners = InkInternal::GetTipCorners(capType, pt.r);
  path.moveTo(pt.x + corners[0].x, pt.y + corners[0].y);
  for (int i = 1; i < 4; ++i) path.lineTo(pt.x + corners[i].x, pt.y + corners[i].y);
  path.close();
  return path;
}

}  // namespace Folio
