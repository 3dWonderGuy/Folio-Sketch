// The last touches on a stroke. See ink_stroke_finisher.hpp.

#include "engine/physics/ink_stroke_finisher.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace Folio {
namespace {

// Distance between two neighbouring points, mm
double Distance(const StrokePoint& a, const StrokePoint& b) {
  return std::hypot(b.x - a.x, b.y - a.y);
}

}  // namespace

// A tap gives the modeler too little to work with, so its dot is made here.
void InkStrokeFinisher::ResolveSingleTapEdgeCase(const std::vector<StylusInputPoint>& rawInputs,
                                                 float tapWidth, std::vector<StrokePoint>& points) {
  if (rawInputs.empty()) return;

  // The modeler returned nothing: put the dot where the pen touched down
  if (points.empty()) {
    const StylusInputPoint& down = rawInputs.front();
    const float pressure = down.pressure >= 0.0f ? down.pressure : kDefaultPressure;
    points.push_back(
        StrokePoint(down.x, down.y, tapWidth * 0.5f, pressure, down.tiltX, down.tiltY));
    return;
  }

  // Shorter than this and the pen did not move at all, mm
  constexpr double kNoMovementMm = 1e-4;
  double length = 0.0;
  for (std::size_t i = 1; i < points.size() && length < kNoMovementMm; ++i) {
    length += Distance(points[i - 1], points[i]);
  }
  // Several points on the same spot would give segments with no direction: keep the first
  if (length < kNoMovementMm) points.resize(1);
}

// Only ever makes the line thinner.
void InkStrokeFinisher::ApplyTailTaper(const InkingConfig& config, const Brush& brush,
                                       std::vector<StrokePoint>& points) {
  const auto& dynamics = config.dynamics;
  const double taperLength = dynamics.tailTaperLengthMm;
  if (taperLength <= 0.0 || points.size() < 2) return;

  // The tip narrows to the thinnest line the settings allow, never to nothing
  const float thinnest = std::min(dynamics.minWidthMultiplier, dynamics.maxWidthMultiplier);
  const float tipRadius = std::max(0.001f, brush.widthMm * thinnest * 0.5f);
  // 1 narrows evenly; higher narrows mostly near the tip
  const float power = dynamics.tailTaperPower > 0.01f ? dynamics.tailTaperPower : 1.0f;

  // The tip itself: thinnest, and no pressure, as the pen has left the paper
  points.back().r = std::min(points.back().r, tipRadius);
  points.back().pressure = 0.0f;

  // Walk back from the tip until the taper length is covered
  double fromTip = 0.0;
  for (std::size_t i = points.size() - 1; i > 0; --i) {
    fromTip += Distance(points[i - 1], points[i]);
    if (fromTip >= taperLength) break;

    // 0 at the tip, 1 where the taper begins
    const float along = static_cast<float>(std::clamp(fromTip / taperLength, 0.0, 1.0));
    const float share = power == 1.0f ? along : std::pow(along, power);

    StrokePoint& point = points[i - 1];
    if (point.r > tipRadius) point.r = tipRadius + (point.r - tipRadius) * share;
    point.pressure *= share;
  }
}

// Made when the host needs them, not stored with the stroke, to save memory.
std::vector<Segment1D> InkStrokeFinisher::BuildCollisionSegments(
    const std::vector<StrokePoint>& points) {
  std::vector<Segment1D> segments;

  // A dot: a segment 0.001 mm long, so that it still has two different ends
  if (points.size() == 1) {
    const StrokePoint& dot = points.front();
    Segment1D segment;
    segment.p0 = dot;
    segment.p1 = Point2D(dot.x + 0.001, dot.y);
    segment.width = dot.r * 2.0f;
    segments.push_back(segment);
    return segments;
  }

  if (points.size() < 2) return segments;
  segments.reserve(points.size() - 1);
  for (std::size_t i = 1; i < points.size(); ++i) {
    Segment1D segment;
    segment.p0 = points[i - 1];
    segment.p1 = points[i];
    segment.width = points[i].r * 2.0f;  // The width where the segment ends
    segments.push_back(segment);
  }
  return segments;
}

}  // namespace Folio
