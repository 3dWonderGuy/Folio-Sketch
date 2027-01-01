// Leaves out the points of a line that cannot be seen at the size it is shown.
//
//   finished stroke -> SmoothCurves -> DropUnseenPoints -> capsules
//
// It runs when a stroke is drawn small, and nothing of it is stored: zooming in shows every detail
// again. StrokePostProcessor::Simplify is for the stored stroke, and also keeps how the line bends.

#ifndef FOLIO_ENGINE_POST_PROCESSING_VISIBLE_DETAIL_HPP_
#define FOLIO_ENGINE_POST_PROCESSING_VISIBLE_DETAIL_HPP_

#include <span>
#include <vector>

#include "core/ink_stroke_data.hpp"

namespace Folio {

// Returns the line with fewer points. Its middle and its edges stay within `errorMm` of where they
// were. The first and the last point are always kept. 0 or less leaves nothing out.
[[nodiscard]] std::vector<StrokePoint> DropUnseenPoints(std::span<const StrokePoint> points,
                                                        double errorMm);

}  // namespace Folio

#endif  // FOLIO_ENGINE_POST_PROCESSING_VISIBLE_DETAIL_HPP_
