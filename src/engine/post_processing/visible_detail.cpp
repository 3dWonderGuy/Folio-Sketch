// DropUnseenPoints: fewer points for a line that is shown small (see visible_detail.hpp).
//
// It goes along the line once. From the last point it kept, it looks how far one straight piece can
// reach. Every point on the way narrows down where that piece may go: it has to pass close to the
// point, with about the same thickness there. When the next point lies outside, the one before it
// is kept, and a new piece starts there.

#include "engine/post_processing/visible_detail.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Folio {
namespace {

double Length(Point2D a) { return std::sqrt(a.x * a.x + a.y * a.y); }
double Cross(Point2D a, Point2D b) { return a.x * b.y - a.y * b.x; }

// Where a straight piece that starts at one point may go
class Piece {
 private:
  StrokePoint m_start;
  double m_placeError;      // How far the middle of the line may be off, mm
  double m_radiusError;     // And its edge on top of that
  double m_farthest = 0.0;  // Of the points passed so far, from the start
  // The piece has to point between these two directions. Not set until a point was passed that is
  // further away than m_placeError.
  bool m_hasDirections = false;
  Point2D m_right, m_left;
  // And the radius has to change by this much for every mm
  double m_leastSlope = -std::numeric_limits<double>::infinity();
  double m_mostSlope = std::numeric_limits<double>::infinity();
  bool m_isBlocked = false;  // It can go no further

 public:
  Piece(const StrokePoint& start, double errorMm)
      : m_start(start), m_placeError(0.5 * errorMm), m_radiusError(0.5 * errorMm) {}

  // True if the piece can end at this point and still show all points it passed
  [[nodiscard]] bool CanEndAt(const StrokePoint& p) const {
    if (m_isBlocked) return false;
    if (!m_hasDirections) return true;
    const Point2D way(p.x - m_start.x, p.y - m_start.y);
    const double distance = Length(way);
    if (distance < m_farthest) return false;  // The line turned back: keep the turning point
    const bool isBetween = Cross(m_right, way) >= 0.0 && Cross(way, m_left) >= 0.0 &&
                           way.x * m_right.x + way.y * m_right.y > 0.0;
    const double change = p.r - m_start.r;
    return isBetween && change >= m_leastSlope * distance && change <= m_mostSlope * distance;
  }

  void Pass(const StrokePoint& p) {
    const Point2D way(p.x - m_start.x, p.y - m_start.y);
    const double distance = Length(way);
    const double change = p.r - m_start.r;
    m_farthest = std::max(m_farthest, distance);

    // As good as the start itself, whichever way the piece goes, unless the thickness differs
    if (distance <= m_placeError) {
      if (std::abs(change) > m_radiusError) m_isBlocked = true;
      return;
    }

    // The two lines from the start that pass the point at the largest distance allowed
    const Point2D ahead(way.x / distance, way.y / distance);
    const double sine = m_placeError / distance;
    const double cosine = std::sqrt(1.0 - sine * sine);
    const Point2D right(ahead.x * cosine + ahead.y * sine, ahead.y * cosine - ahead.x * sine);
    const Point2D left(ahead.x * cosine - ahead.y * sine, ahead.y * cosine + ahead.x * sine);
    if (!m_hasDirections || Cross(m_right, right) > 0.0) m_right = right;
    if (!m_hasDirections || Cross(m_left, left) < 0.0) m_left = left;
    m_hasDirections = true;

    m_leastSlope = std::max(m_leastSlope, (change - m_radiusError) / distance);
    m_mostSlope = std::min(m_mostSlope, (change + m_radiusError) / distance);
  }
};

}  // namespace

std::vector<StrokePoint> DropUnseenPoints(std::span<const StrokePoint> points, double errorMm) {
  // Points without a thickness get the brush's when they are drawn, so nothing can be said here
  const bool hasThickness =
      std::all_of(points.begin(), points.end(), [](const StrokePoint& p) { return p.r > 0.0f; });
  if (points.size() < 3 || !(errorMm > 0.0) || !hasThickness) {
    return {points.begin(), points.end()};
  }

  std::vector<StrokePoint> kept = {points.front()};
  Piece piece(points.front(), errorMm);
  for (size_t i = 1; i < points.size(); ++i) {
    if (!piece.CanEndAt(points[i])) {
      kept.push_back(points[i - 1]);
      piece = Piece(points[i - 1], errorMm);
    }
    piece.Pass(points[i]);
  }
  kept.push_back(points.back());
  return kept;
}

}  // namespace Folio
