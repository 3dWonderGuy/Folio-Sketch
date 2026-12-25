#pragma once
// Prepares a stroke's points before its outline is built: drops the ones that add nothing and
// softens sudden width changes. Not for use outside the outline code.

#include "core/ink_stroke_data.hpp"
#include <vector>
#include <span>
#include <cstddef>

namespace Folio {
namespace InkInternal {

// Keeps no state, so every function is static
class StrokeFilter {
public:
    // Drops points that are too close together to matter, compared to the stroke's width. Points that
    // lie completely inside the first dot (the pen landing and pressing down) are merged into it.
    static std::vector<StrokePoint> PreFilterPoints(std::span<const StrokePoint> pts);

    // Limits how fast the width may change: the radius changes by at most maxSlope mm for every mm
    // travelled. Without it a sudden jump in pressure makes a spike in the outline.
    static void RegularizeRadiusSlope(std::vector<StrokePoint>& pts, double maxSlope = 0.85);
};

} // namespace InkInternal
} // namespace Folio
