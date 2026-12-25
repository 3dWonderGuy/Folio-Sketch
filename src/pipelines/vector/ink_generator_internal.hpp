#pragma once
// The pen-tip helpers that the InkGenerator source files share. Not for use outside
// pipelines/vector/. The code is in ink_generator_caps.cpp.

#include "pipelines/vector/ink_generator.hpp"
#include <vector>
#include <cmath>
#include <algorithm>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace Folio {
namespace InkInternal {

// The corners of a pen tip around (0, 0), for a stroke of radius r
std::vector<Point2D> GetNibVertices(CapType capType, double r);

// Where the two edges of the stroke lie, measured from the centerline. (nx, ny) is the direction
// straight across the stroke, length 1.
void GetRibbonOffsets(CapType capType, double r, double nx, double ny,
                      Point2D& outLeft, Point2D& outRight);

// Draws a round end from startPt to endPt, bulging in the direction (ux, uy)
void TraceRoundCap(InkPath& path,
                   const StrokePoint& center,
                   const Point2D& startPt,
                   const Point2D& endPt,
                   double ux, double uy);

// Draws a square or chisel end from startPt to endPt, following the corners of the pen tip on the
// side of (ux, uy)
void TracePolygonCap(InkPath& path,
                     const StrokePoint& center,
                     const Point2D& startPt,
                     const Point2D& endPt,
                     double ux, double uy,
                     CapType capType);

} // namespace InkInternal
} // namespace Folio
