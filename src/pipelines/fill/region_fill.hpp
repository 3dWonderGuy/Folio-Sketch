#pragma once
// The paint bucket: finds the area around a point that ink closes off, even when several strokes
// together make the border.
//
// This only finds the area; it draws nothing. The result says what the area looks like, how big it
// is and whether it is closed. The application decides whether to accept it, and can turn it into a
// shape with ShapeFromRegion. For filling one stroke or shape whose outline is already known, see
// ink_fill.hpp.
//
// All units are world millimeters.

#include <cstdint>
#include <span>
#include <vector>
#include "core/ink_stroke_data.hpp"
#include "core/shape_geometry.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio {

// One piece of ink that paint cannot cross: a line from a to b with round ends
struct FillBarrier {
    Point2D a, b;
    double radiusMm = 0.0;
    uint32_t source = 0; // The caller's own number for it, such as a stroke index; see FillRegion::sources
};

// How the area is searched for and which sizes are accepted
struct RegionFillSettings {
    double cellMm     = 0.25;    // Grid step; raised automatically for very large drawings
    double gapMm      = 1.5;     // Openings up to this width do not let paint out
    double overlapMm  = 0.25;    // How far the area reaches under the ink around it
    double maxAreaMm2 = 30000.0; // Larger areas are reported as TooBig
    double minAreaMm2 = 4.0;     // Smaller areas are reported as TooSmall
    double minHoleMm2 = 25.0;    // Smaller islands inside the area are painted over
};

// What the search found
enum class RegionStatus : uint8_t {
    Ok,        // A closed area of an accepted size
    Unbounded, // Paint would run off the drawing: nothing is returned
    TooBig,    // Closed, outline returned, but over maxAreaMm2
    TooSmall,  // Closed, but under minAreaMm2
    OnInk      // The point is on ink, or in a space narrower than gapMm
};

// The area that was found. Only `status` means anything when it is Unbounded or OnInk.
struct FillRegion {
    RegionStatus status = RegionStatus::Unbounded;
    std::vector<Point2D> outline;            // The outer border
    std::vector<std::vector<Point2D>> holes; // Borders of unpainted islands inside it
    double areaMm2 = 0.0;
    std::vector<uint32_t> sources; // The barriers that border the area: FillBarrier::source, sorted, no repeats

    // How the paint spread from the tapped point, used by BuildSpreadInstances
    int gridWidth = 0, gridHeight = 0;
    double cellMm = 0.0;
    Point2D origin;
    std::vector<uint32_t> reachedAt; // Per cell: step it was reached (from 1), 0 = not part of the area
    uint32_t steps = 0; // The last step in reachedAt
};

// Finds the closed area around `point`. `barriers` is all the ink that can stop the paint.
[[nodiscard]] FillRegion FindFillRegion(std::span<const FillBarrier> barriers, Point2D point,
                                        const RegionFillSettings& settings = {});

// Draws the paint part way through spreading, for an animation: progress 0 is the tapped point, 1
// the whole area. Replaces `out`. The capsules overlap, so draw them as one layer.
void BuildSpreadInstances(const FillRegion& region, double progress, uint32_t premulColorRgba,
                          std::vector<CapsuleInstance>& out);

// The area as a shape of its own, which can then be moved, scaled and rotated. Empty when the
// region has no outline.
[[nodiscard]] ShapeDefinition ShapeFromRegion(const FillRegion& region);

} // namespace Folio
