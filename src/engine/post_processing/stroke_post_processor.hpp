// Clean-up of a finished stroke, after the pen lifted.
//
//   pen up -> SmoothRadiiGaussian (evens the width) -> Simplify (drops points) -> finished stroke
//
// InkEngine runs each one only if the settings ask for it. The shape recognizer also uses
// Simplify, to find the corners of a drawing.

#ifndef FOLIO_ENGINE_POST_PROCESSING_STROKE_POST_PROCESSOR_HPP_
#define FOLIO_ENGINE_POST_PROCESSING_STROKE_POST_PROCESSOR_HPP_

#include <vector>

#include "core/ink_stroke_data.hpp"

namespace Folio {

// Only static functions: there is nothing to remember between strokes
class StrokePostProcessor {
 public:
  // Returns the stroke with the points left out that add nothing. A run of points becomes one
  // straight piece only if every one of them stays within all three limits:
  //   toleranceMm      how far a point may be from the straight piece, mm
  //   maxTurnDeg       how far the line's direction may differ from it, degrees
  //   radiusTolerance  how far the width may differ from an even change, as a share (0.08 = 8%)
  // The first and last points are always kept. A tolerance of 0 or less keeps everything.
  [[nodiscard]] static std::vector<StrokePoint> Simplify(const std::vector<StrokePoint>& points,
                                                         float toleranceMm, float maxTurnDeg,
                                                         float radiusTolerance);

  // Evens out bumps in the width, changing only each point's radius. Every radius becomes an
  // average of those near it along the line, the nearest counting most.
  //   sigmaMm  how far along the line the average reaches, mm (3 times this at most)
  //   passes   how many times to repeat it
  static void SmoothRadiiGaussian(std::vector<StrokePoint>& points, float sigmaMm,
                                  int passes) noexcept;
};

}  // namespace Folio

#endif  // FOLIO_ENGINE_POST_PROCESSING_STROKE_POST_PROCESSOR_HPP_
