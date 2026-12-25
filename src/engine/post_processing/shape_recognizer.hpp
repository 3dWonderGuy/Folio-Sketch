// Recognizes what shape a drawn line was meant to be, and draws it cleanly.
//
//   drawn points -> ClassifyAndFit -> a ShapeDefinition and its clean outline, or "None"
//
// An open line can only be a straight line. A closed one is tried, in this order, as:
//   1. pentagon, star or heart       by comparing whole outlines (shape_templates.cpp)
//   2. triangle or four-sided shape  by its corners              (shape_polygons.cpp)
//   3. circle or ellipse             by how round it is          (shape_recognizer.cpp)
// The limits for each are in InkingConfig::shapeSnapping.

#ifndef FOLIO_ENGINE_POST_PROCESSING_SHAPE_RECOGNIZER_HPP_
#define FOLIO_ENGINE_POST_PROCESSING_SHAPE_RECOGNIZER_HPP_

#include <vector>

#include "core/ink_config.hpp"
#include "core/ink_stroke_data.hpp"
#include "core/shape_types.hpp"

namespace Folio {

// Only static functions: it remembers nothing between drawings.
class ShapeRecognizer {
 public:
  // The shape the points look like. type is None if the recognizer is not sure enough, and the
  // line should then stay as drawn.
  [[nodiscard]] static ShapeRecognitionResult ClassifyAndFit(
      const std::vector<StrokePoint>& points, const InkingConfig& config = InkingConfig{});
};

}  // namespace Folio

#endif  // FOLIO_ENGINE_POST_PROCESSING_SHAPE_RECOGNIZER_HPP_
