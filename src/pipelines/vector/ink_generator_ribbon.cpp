// Outlines of unbroken lines (InkGenerator::BuildSolidRibbon): prepares the points, lays an edge
// along each side, and joins the edges into one closed loop.

#include "pipelines/vector/ink_generator.hpp"
#include "ink_generator_internal.hpp"
#include "pipelines/vector/ink_stroke_filter.hpp"
#include "pipelines/vector/ink_geometry_utils.hpp"
#include "ink_ribbon_corner.hpp"

#include <vector>
#include <cmath>
#include <algorithm>

namespace Folio {
using namespace Folio::InkInternal;

namespace {

// Builds the outline from points that are already cleaned up.
//
// An open stroke becomes one loop: forwards along the left edge, around the end, back along the
// right edge, and around the start. A closed shape becomes two loops running in opposite
// directions, so a renderer that uses the non-zero rule leaves the middle empty.
InkPath BuildSingleRibbon(const std::vector<StrokePoint>& cleanPts,
                          CapType capType,
                          bool isClosedPolygon) {
    InkPath path;
    if (cleanPts.empty()) return path;
    if (cleanPts.size() == 1) return InkGenerator::TraceCap(cleanPts[0], capType);

    const size_t N = cleanPts.size();
    // A ring needs at least three corners, plus the first one repeated at the end. M is the number
    // of different corners.
    bool isClosed = isClosedPolygon && (N >= 4) &&
                    (std::hypot(cleanPts.back().x - cleanPts.front().x,
                                cleanPts.back().y - cleanPts.front().y) < 1e-4);
    const size_t M = isClosed ? (N - 1) : N;

    std::vector<SegmentInfo> segs = ComputeSegments(cleanPts);
    if (segs.empty()) return path;

    std::vector<Point2D> leftPts;
    std::vector<Point2D> rightPts;
    leftPts.reserve(N * 2);
    rightPts.reserve(N * 2);

    if (isClosed) {
        // Closed shape: every point is a bend, and the first one follows the last
        for (size_t i = 0; i < M; ++i) {
            const auto& sIn  = (i == 0) ? segs[M - 1] : segs[i - 1];
            const auto& sOut = segs[i];
            ProcessCorner(cleanPts[i], capType, sIn, sOut, leftPts, rightPts);
        }

        PruneSwallowtailLoops(leftPts);
        PruneSwallowtailLoops(rightPts);

        if (leftPts.empty() || rightPts.empty()) return path;

        // The left edge forwards
        path.move_to(leftPts[0].x, leftPts[0].y);
        for (size_t i = 1; i < leftPts.size(); ++i) {
            path.line_to(leftPts[i].x, leftPts[i].y);
        }
        path.close();

        // The right edge backwards
        path.move_to(rightPts.back().x, rightPts.back().y);
        for (size_t i = rightPts.size() - 1; i > 0; --i) {
            path.line_to(rightPts[i - 1].x, rightPts[i - 1].y);
        }
        path.close();
        return path;
    }

    // Open stroke. The first point: one position on each side.
    {
        Point2D offL0, offR0;
        GetRibbonOffsets(capType, std::max(0.0f, cleanPts[0].r), segs[0].nx, segs[0].ny, offL0, offR0);
        leftPts.push_back({ cleanPts[0].x + offL0.x, cleanPts[0].y + offL0.y });
        rightPts.push_back({ cleanPts[0].x + offR0.x, cleanPts[0].y + offR0.y });
    }

    // Every point in between is a bend
    for (size_t i = 1; i < N - 1; ++i) {
        ProcessCorner(cleanPts[i], capType, segs[i - 1], segs[i], leftPts, rightPts);
    }

    // The last point
    {
        const auto& lastSeg = segs.back();
        Point2D offL_end, offR_end;
        GetRibbonOffsets(capType, std::max(0.0f, cleanPts.back().r), lastSeg.nx, lastSeg.ny, offL_end, offR_end);
        Point2D endL = { cleanPts.back().x + offL_end.x, cleanPts.back().y + offL_end.y };
        Point2D endR = { cleanPts.back().x + offR_end.x, cleanPts.back().y + offR_end.y };

        PushTerminalCap(leftPts, endL, lastSeg.ux, lastSeg.uy);
        PushTerminalCap(rightPts, endR, lastSeg.ux, lastSeg.uy);
    }

    // Cut out the loops that an edge makes in tight bends
    PruneSwallowtailLoops(leftPts);
    PruneSwallowtailLoops(rightPts);

    if (leftPts.empty() || rightPts.empty()) return path;

    // Join it all into one loop: left edge, end cap, right edge backwards, start cap
    path.move_to(leftPts[0].x, leftPts[0].y);

    for (size_t i = 1; i < leftPts.size(); ++i) {
        path.line_to(leftPts[i].x, leftPts[i].y);
    }

    const auto& lastSeg = segs.back();
    InkGenerator::TraceCap(path, cleanPts.back(), leftPts.back(), rightPts.back(), capType, /*isTail=*/true, lastSeg.ux, lastSeg.uy);

    if (rightPts.size() > 1) {
        for (size_t i = rightPts.size() - 1; i > 0; --i) {
            path.line_to(rightPts[i - 1].x, rightPts[i - 1].y);
        }
    }

    InkGenerator::TraceCap(path, cleanPts.front(), leftPts[0], rightPts[0], capType, /*isTail=*/false, -segs[0].ux, -segs[0].uy);

    path.close();
    return path;
}

} // namespace

// Prepares the points and passes them to BuildSingleRibbon
InkPath InkGenerator::BuildSolidRibbon(const std::vector<StrokePoint>& pts, CapType capType, bool isClosedPolygon) {
    if (pts.empty()) {
        return InkPath{};
    }

    if (pts.size() == 1) {
        return TraceCap(pts[0], capType);
    }

    // 1. Drop the points that add nothing
    std::vector<StrokePoint> cleanPts = StrokeFilter::PreFilterPoints(pts);

    // A stroke that hardly moved is a tap
    if (cleanPts.size() <= 1) {
        return TraceCap(cleanPts.empty() ? pts[0] : cleanPts[0], capType);
    }

    // 2. Soften sudden width changes
    StrokeFilter::RegularizeRadiusSlope(cleanPts);

    // 3. A closed shape must end where it began. Dropping points can have removed that last one.
    if (isClosedPolygon) {
        if (cleanPts.size() >= 3) {
            if (std::hypot(cleanPts.back().x - cleanPts.front().x,
                           cleanPts.back().y - cleanPts.front().y) >= 1e-4) {
                cleanPts.push_back(cleanPts.front());
            }
        }
        return BuildSingleRibbon(cleanPts, capType, true);
    }

    // An open stroke is one piece, whatever its bends: ProcessCorner and PruneSwallowtailLoops
    // handle even a line that turns straight back
    return BuildSingleRibbon(cleanPts, capType, false);
}

} // namespace Folio


