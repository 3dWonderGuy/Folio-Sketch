#pragma once
// Small geometry helpers for building stroke outlines: directions along the line, whether two lines
// cross, and removing the loops where an edge crosses itself. Not for use outside
// pipelines/vector/.

#include "core/ink_stroke_data.hpp"
#include <vector>
#include <span>
#include <cstddef>

namespace Folio {
namespace InkInternal {

// The piece of centerline between two neighbouring points
struct SegmentInfo {
    double len = 0.0; // Length, mm
    double ux = 1.0;  // Direction of travel, length 1
    double uy = 0.0;
    double nx = 0.0;  // Straight across it, towards the left edge, length 1
    double ny = 1.0;
};

// The pieces between all neighbouring points: one fewer than there are points
std::vector<SegmentInfo> ComputeSegments(std::span<const StrokePoint> cleanPts);

// Whether the lines p1-p2 and p3-p4 cross; outHit is the spot. Touching at an end counts too, which
// is what cutting out loops needs.
bool IntersectSegments(const Point2D& p1, const Point2D& p2,
                       const Point2D& p3, const Point2D& p4,
                       Point2D& outHit);

// Cuts out the small loops an edge makes in a tight bend. When the bend is sharper than the stroke
// is wide, the inner edge folds over itself like a fish tail. Only looks maxLoopSpan points ahead,
// so a stroke that crosses itself on purpose stays as it is.
void PruneSwallowtailLoops(std::vector<Point2D>& rail, size_t maxLoopSpan = 40);

} // namespace InkInternal
} // namespace Folio
