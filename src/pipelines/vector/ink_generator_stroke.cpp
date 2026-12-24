#include "pipelines/vector/ink_generator.hpp"
#include "ink_generator_internal.hpp"

#include <vector>
#include <cmath>
#include <algorithm>

namespace Folio {
// =============================================================================
// OPEN STROKE BUILDER
// =============================================================================

/**
 * @brief Top-level open stroke dispatcher.
 *
 * Handles single-point taps, continuous solid ribbons, and discontinuous pattern generation
 * (dashed, dotted, dash-dot).
 *
 * @param centerline Ordered list of smoothed stroke points with radii.
 * @param capType Nib profile for endpoints (Round, Chisel, Square).
 * @param pattern Stroke pattern.
 * @return Completed 2D closed polygon path representing the stroke.
 */
InkPath InkGenerator::BuildStroke(const std::vector<StrokePoint>& centerline,
                                  CapType capType,
                                  StrokePattern pattern) {
    if (centerline.empty()) return InkPath{};
    // Single tap (zero motion distance): trace the stationary nib footprint
    if (centerline.size() == 1) return TraceCap(centerline[0], capType);

    // Continuous solid line: routes to ribbon generator (miter corner solver)
    if (pattern == StrokePattern::Solid) {
        return BuildSolidRibbon(centerline, capType);
    }
    // Discontinuous patterns (Dotted, Dashed, DashDot)
    return ApplyDiscontinuousPattern(centerline, pattern);
}

} // namespace Folio


