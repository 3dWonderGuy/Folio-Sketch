// Outlines of open strokes, the kind with two ends (InkGenerator::BuildStroke).

#include "pipelines/vector/ink_generator.hpp"
#include "ink_generator_internal.hpp"

#include <vector>
#include <cmath>
#include <algorithm>

namespace Folio {
// Chooses between a tap, an unbroken line and a dashed or dotted one
InkPath InkGenerator::BuildStroke(const std::vector<StrokePoint>& centerline,
                                  CapType capType,
                                  StrokePattern pattern) {
    if (centerline.empty()) return InkPath{};
    // A tap leaves the shape of the pen tip
    if (centerline.size() == 1) return TraceCap(centerline[0], capType);

    if (pattern == StrokePattern::Solid) {
        return BuildSolidRibbon(centerline, capType);
    }
    return ApplyDiscontinuousPattern(centerline, pattern);
}

} // namespace Folio


