// From an InkPath back to plain points, for turning vector drawings into strokes and shapes.

#ifndef FOLIO_PIPELINES_VECTOR_PATH_LINES_HPP_
#define FOLIO_PIPELINES_VECTOR_PATH_LINES_HPP_

#include <vector>

#include "core/ink_stroke_data.hpp"
#include "core/shape_geometry.hpp"
#include "pipelines/vector/ink_path.hpp"

namespace Folio {

// The points of each separate line of the path. Curves are split finely enough to stay within
// toleranceMm. A closed line ends at its first point. A line with no length is a single point, and
// a move that nothing is drawn after gives no line.
[[nodiscard]] std::vector<std::vector<Point2D>> SplitIntoLines(const InkPath& path,
                                                               double toleranceMm);

// The areas that the path fills with the non-zero rule, each with its holes. Its lines may lie
// inside each other, but may not cross.
[[nodiscard]] std::vector<ShapeDefinition> FindFilledShapes(const InkPath& path,
                                                            double toleranceMm);

}  // namespace Folio

#endif  // FOLIO_PIPELINES_VECTOR_PATH_LINES_HPP_
