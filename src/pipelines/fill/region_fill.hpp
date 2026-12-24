#pragma once
/**
 * @file src/pipelines/fill/region_fill.hpp
 * @brief Paint bucket: finds the area around a point that ink encloses, however many strokes made it.
 *
 * Nothing is filled here. The result says what the area is, how big, and whether it is closed;
 * the application decides whether to accept it (and can turn it into a shape with ShapeFromRegion).
 * All units are world millimetres.
 */

#include <cstdint>
#include <span>
#include <vector>
#include "core/ink_stroke_data.hpp"
#include "core/shape_geometry.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio {

/// One piece of ink the paint cannot cross
struct FillBarrier {
    Point2D a, b;
    double radiusMm = 0.0;
    uint32_t source = 0; ///< Caller's id (a stroke, say), reported back for the pieces that border the area
};

struct RegionFillSettings {
    double cellMm     = 0.25;    ///< Grid step; raised automatically for very large drawings
    double gapMm      = 1.5;     ///< Openings up to this width do not let paint out
    double overlapMm  = 0.25;    ///< How far the area reaches under the ink around it
    double maxAreaMm2 = 30000.0; ///< Larger areas are reported as TooBig
    double minAreaMm2 = 4.0;
    double minHoleMm2 = 25.0;    ///< Smaller islands inside the area are painted over
};

enum class RegionStatus : uint8_t {
    Ok,
    Unbounded, ///< Paint would run off the drawing: nothing is returned
    TooBig,    ///< Closed, outline returned, but over maxAreaMm2
    TooSmall,
    OnInk      ///< The point is on ink, or in a space narrower than gapMm
};

struct FillRegion {
    RegionStatus status = RegionStatus::Unbounded;
    std::vector<Point2D> outline;
    std::vector<std::vector<Point2D>> holes;
    double areaMm2 = 0.0;
    std::vector<uint32_t> sources; ///< Sorted, unique

    // How the paint spread from the point, for BuildSpreadInstances
    int gridWidth = 0, gridHeight = 0;
    double cellMm = 0.0;
    Point2D origin;
    std::vector<uint32_t> reachedAt; ///< Per cell: step it was reached (from 1), 0 = not part of the area
    uint32_t steps = 0;
};

[[nodiscard]] FillRegion FindFillRegion(std::span<const FillBarrier> barriers, Point2D point,
                                        const RegionFillSettings& settings = {});

/// The paint part way through spreading (progress 0..1), as opaque capsules. Draw them as one layer.
void BuildSpreadInstances(const FillRegion& region, double progress, uint32_t premulColorRgba,
                          std::vector<CapsuleInstance>& out);

/// The area as its own shape, which can then be moved, scaled and rotated
[[nodiscard]] ShapeDefinition ShapeFromRegion(const FillRegion& region);

} // namespace Folio
