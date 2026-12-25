#pragma once
// Corners of a stroke outline: where the two edges go at each point where the stroke bends. Not for
// use outside pipelines/vector/.

#include "core/ink_stroke_data.hpp"
#include "pipelines/vector/ink_generator.hpp"
#include "pipelines/vector/ink_geometry_utils.hpp"
#include <vector>

namespace Folio {
namespace InkInternal {

// Adds a point to an edge, unless it is on top of the last one
void PushMonotonic(std::vector<Point2D>& sidePts, Point2D pt);

// Adds the last point of an edge, first removing points that reach past it. (tX, tY) is the
// direction the stroke ends in.
void PushTerminalCap(std::vector<Point2D>& sidePts, Point2D pt, double tX, double tY);

// Adds the edge points for one bend to leftPts and rightPts. sIn is the piece of centerline before
// the point, sOut the piece after it.
void ProcessCorner(const StrokePoint& pt,
                   CapType capType,
                   const SegmentInfo& sIn,
                   const SegmentInfo& sOut,
                   std::vector<Point2D>& leftPts,
                   std::vector<Point2D>& rightPts);

} // namespace InkInternal
} // namespace Folio
