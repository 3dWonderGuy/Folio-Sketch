// Keeps a line round after its unneeded points were dropped.
//
//   finished stroke -> SmoothCurves (adds points on a curve) -> capsules or outline
//
// StrokePostProcessor::Simplify leaves few points, which are joined by straight pieces, so round
// parts get visible corners. SmoothCurves joins them with a curve instead. It runs each time a
// stroke is drawn, and the added points are not stored, so the stroke stays small.

#ifndef FOLIO_ENGINE_POST_PROCESSING_CURVE_SMOOTHING_HPP_
#define FOLIO_ENGINE_POST_PROCESSING_CURVE_SMOOTHING_HPP_

#include <span>
#include <vector>

#include "core/ink_stroke_data.hpp"

namespace Folio {

// The point t of the way from a to b, 0 to 1, with everything the pen reported there.
[[nodiscard]] StrokePoint PointBetween(const StrokePoint& a, const StrokePoint& b, double t);

// Returns the line with points added where it bends. It still goes through every point of
// `points`. Straight parts get no extra points, and corners sharper than 60 degrees stay sharp.
//   maxTurnDeg  about how far the line may turn from one piece to the next, degrees. Less is
//               rounder, with more pieces to draw. 0 or less adds nothing.
[[nodiscard]] std::vector<StrokePoint> SmoothCurves(std::span<const StrokePoint> points,
                                                    float maxTurnDeg);

}  // namespace Folio

#endif  // FOLIO_ENGINE_POST_PROCESSING_CURVE_SMOOTHING_HPP_
