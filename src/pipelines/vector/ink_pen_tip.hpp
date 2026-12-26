#pragma once
// The pen tip: its shape, and the part of its edge that shows where a stroke bends or ends. Not for
// use outside pipelines/vector/.
//
// Angles are in radians, measured from the center of the tip. 0 points right, and with +Y pointing
// down a growing angle turns clockwise on screen.

#include <array>
#include <vector>

#include "core/ink_stroke_data.hpp"
#include "pipelines/vector/ink_generator.hpp"

namespace Folio {
namespace InkInternal {

// The four corners of a square or chisel tip around (0, 0), clockwise. r is half the stroke width.
std::array<Point2D, 4> GetTipCorners(CapType tip, double r);

// Adds a point to an edge, unless the edge is already there
void AddEdgePoint(std::vector<Point2D>& edge, Point2D point);

// The spot on the tip that sticks out farthest in one direction. Moving the pen at right angles to
// that direction draws an edge there.
Point2D TipEdgeAt(const StrokePoint& center, CapType tip, double angle);

// Follows the edge of the tip from one direction to another and adds it to `edge`: an arc for a
// round tip, the corners for the others. sweep is how far to go; negative goes the other way
// round. toleranceMm is how far the straight pieces of the arc may stray from a true circle.
void FollowTip(std::vector<Point2D>& edge, const StrokePoint& center, CapType tip, double fromAngle,
               double sweep, double toleranceMm);

}  // namespace InkInternal
}  // namespace Folio
