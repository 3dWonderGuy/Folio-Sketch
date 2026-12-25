// The last touches on a stroke, after the modeler is done with it.
//
//   pen up -> ResolveSingleTapEdgeCase -> ApplyTailTaper -> finished stroke
//
// Also turns a finished stroke into line pieces for erasing and selecting.

#ifndef FOLIO_ENGINE_PHYSICS_INK_STROKE_FINISHER_HPP_
#define FOLIO_ENGINE_PHYSICS_INK_STROKE_FINISHER_HPP_

#include <vector>

#include "core/ink_config.hpp"
#include "core/ink_stroke_data.hpp"
#include "engine/brush/brush.hpp"

namespace Folio {

// Only static functions: there is nothing to remember between strokes
class InkStrokeFinisher {
 public:
  // A tap has to leave a dot. If the pen never really moved, the points become a single one,
  // made from the first pen sample if the modeler returned none. tapWidth is the dot's width, mm.
  static void ResolveSingleTapEdgeCase(const std::vector<StylusInputPoint>& rawInputs,
                                       float tapWidth, std::vector<StrokePoint>& points);

  // Narrows the end of the stroke toward its tip, like a pen flicked off the paper. Does nothing
  // unless config.dynamics.tailTaperLengthMm is above 0.
  static void ApplyTailTaper(const InkingConfig& config, const Brush& brush,
                             std::vector<StrokePoint>& points);

  // One segment between each pair of neighbouring points, as wide as the ink there. A single dot
  // gives one very short segment.
  [[nodiscard]] static std::vector<Segment1D> BuildCollisionSegments(
      const std::vector<StrokePoint>& points);
};

}  // namespace Folio

#endif  // FOLIO_ENGINE_PHYSICS_INK_STROKE_FINISHER_HPP_
