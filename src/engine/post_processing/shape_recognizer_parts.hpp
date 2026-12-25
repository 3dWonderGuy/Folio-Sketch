// The steps of the shape recognizer that live in their own files. Only the recognizer includes
// this; everything else uses shape_recognizer.hpp.

#ifndef FOLIO_ENGINE_POST_PROCESSING_SHAPE_RECOGNIZER_PARTS_HPP_
#define FOLIO_ENGINE_POST_PROCESSING_SHAPE_RECOGNIZER_PARTS_HPP_

#include <vector>

#include "core/ink_config.hpp"
#include "core/ink_stroke_data.hpp"
#include "core/shape_types.hpp"

namespace Folio::shape_detail {

// Records the shape and draws its outline from it, so that the two always agree. radius is half
// the line width, mm.
void Describe(ShapeRecognitionResult& result, ShapeDefinition shape, float radius);

// Pentagon, star and heart. Counting corners cannot tell them apart, so the whole outline is
// compared with a model of each. polygon holds the corners found in the stroke. True if one
// matched, with result filled in.
bool MatchTemplates(const std::vector<Point2D>& stroke, const std::vector<Point2D>& polygon,
                    const InkingConfig::ShapeSnapping& snap, float radius,
                    ShapeRecognitionResult& result);

// The corners of a closed drawing. closingGap: ends this close together are one corner, mm.
// width and height: the size of the drawing, mm.
std::vector<StrokePoint> FindCorners(const std::vector<StrokePoint>& points, float closingGap,
                                     float width, float height,
                                     const InkingConfig::ShapeSnapping& snap);

// How far the drawing is from the polygon through `corners`: the typical distance to its edges,
// as a share of the drawing's size
float PolygonMiss(const std::vector<Point2D>& drawing, const std::vector<StrokePoint>& corners,
                  float width, float height);

// Which four-sided shape these four corners make
RecognizedShapeType ClassifyQuadrilateral(const std::vector<StrokePoint>& corners,
                                          const InkingConfig::ShapeSnapping& snap);

// Fills in result for a triangle or a four-sided shape of the type in result.type, tidying the
// corners on the way. A nearly right triangle becomes a right triangle.
void DescribeFromCorners(ShapeRecognitionResult& result, std::vector<StrokePoint>& corners,
                         const InkingConfig::ShapeSnapping& snap, float radius);

// The angle, moved onto 0, 45, 90 degrees and so on if close enough (snap.axisSnapAngleDeg)
float SnapToAxis(float angleRad, const InkingConfig::ShapeSnapping& snap);

}  // namespace Folio::shape_detail

#endif  // FOLIO_ENGINE_POST_PROCESSING_SHAPE_RECOGNIZER_PARTS_HPP_
