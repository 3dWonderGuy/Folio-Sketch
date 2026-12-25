// The start of the outline code (InkGenerator::GenerateStroke), and outlines of closed shapes such
// as rectangles (InkGenerator::BuildPolygon).

#include "pipelines/vector/ink_generator.hpp"

#include <vector>
#include <cmath>

namespace Folio {

// A closed shape needs three corners or more; anything less is drawn as an open stroke
InkPath InkGenerator::GenerateStroke(const std::vector<StrokePoint>& centerline,
                                      CapType capType,
                                      StrokePattern pattern,
                                      bool isStandardShape) {
    if (centerline.empty()) return InkPath{};

    if (isStandardShape && centerline.size() >= 3) {
        return BuildPolygon(centerline, pattern);
    } else {
        return BuildStroke(centerline, capType, pattern);
    }
}

// A closed shape is a ring: it has no ends, and its corners are always round
InkPath InkGenerator::BuildPolygon(const std::vector<StrokePoint>& centerline,
                                    StrokePattern pattern) {
    if (centerline.empty()) return InkPath{};

    // Copy the points only when the first one has to be added at the end to close the ring
    const std::vector<StrokePoint>* ptsPtr = &centerline;
    std::vector<StrokePoint> closed;
    double dx = centerline.back().x - centerline.front().x;
    double dy = centerline.back().y - centerline.front().y;

    if (std::hypot(dx, dy) > 1e-5) {
        closed = centerline;
        closed.push_back(centerline.front());
        ptsPtr = &closed;
    }

    const auto& pts = *ptsPtr;
    if (pts.size() == 1) return TraceCap(pts[0], CapType::Round);

    if (pattern == StrokePattern::Solid) {
        return BuildSolidRibbon(pts, CapType::Round, /*isClosedPolygon=*/true);
    }

    return ApplyDiscontinuousPattern(pts, pattern);
}

} // namespace Folio

