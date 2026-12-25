// The geometry helpers declared in ink_geometry_utils.hpp.

#include "ink_geometry_utils.hpp"
#include <cmath>
#include <algorithm>

namespace Folio {
namespace InkInternal {

// Direction and length of every piece of the line, worked out once and used by all the steps
std::vector<SegmentInfo> ComputeSegments(std::span<const StrokePoint> cleanPts) {
    if (cleanPts.size() < 2) return {};

    const size_t N = cleanPts.size();
    std::vector<SegmentInfo> segs(N - 1);

    for (size_t i = 0; i < N - 1; ++i) {
        double dx = cleanPts[i + 1].x - cleanPts[i].x;
        double dy = cleanPts[i + 1].y - cleanPts[i].y;
        double len = std::hypot(dx, dy);
        segs[i].len = len;
        // Two points on the same spot have no direction. Borrow the one before, or point right at
        // the start.
        if (len > 1e-7) {
            segs[i].ux = dx / len;
            segs[i].uy = dy / len;
            segs[i].nx =  segs[i].uy;
            segs[i].ny = -segs[i].ux;
        } else {
            if (i > 0) {
                segs[i] = segs[i - 1];
            } else {
                segs[i].ux = 1.0;
                segs[i].uy = 0.0;
                segs[i].nx = 0.0;
                segs[i].ny = -1.0;
            }
        }
    }
    return segs;
}

// Lines that only touch at an end count too, hence the small margins below 0 and above 1
bool IntersectSegments(const Point2D& p1, const Point2D& p2,
                       const Point2D& p3, const Point2D& p4,
                       Point2D& outHit) {
    // Lines whose boxes do not touch cannot cross. This is much cheaper than the full test and
    // settles most pairs.
    double min1X = std::min(p1.x, p2.x), max1X = std::max(p1.x, p2.x);
    double min1Y = std::min(p1.y, p2.y), max1Y = std::max(p1.y, p2.y);
    double min2X = std::min(p3.x, p4.x), max2X = std::max(p3.x, p4.x);
    double min2Y = std::min(p3.y, p4.y), max2Y = std::max(p3.y, p4.y);

    if (max1X < min2X - 1e-6 || min1X > max2X + 1e-6 ||
        max1Y < min2Y - 1e-6 || min1Y > max2Y + 1e-6) {
        return false;
    }

    double d1x = p2.x - p1.x;
    double d1y = p2.y - p1.y;
    double d2x = p4.x - p3.x;
    double d2y = p4.y - p3.y;

    double denom = d1x * d2y - d1y * d2x;
    if (std::abs(denom) < 1e-9) return false; // Parallel

    // u and v say where the crossing lies on each line: 0 is its start, 1 its end
    double invDenom = 1.0 / denom;
    double u = ((p3.x - p1.x) * d2y - (p3.y - p1.y) * d2x) * invDenom;
    double v = ((p3.x - p1.x) * d1y - (p3.y - p1.y) * d1x) * invDenom;

    if (u < -1e-5 || u > 1.0 + 1e-5 || v < -1e-5 || v > 1.0 + 1e-5) return false;
    outHit.x = p1.x + u * d1x;
    outHit.y = p1.y + u * d1y;
    return true;
}

// For each piece of the edge, looks for the farthest nearby piece that crosses it, and replaces
// everything between them by the crossing point
void PruneSwallowtailLoops(std::vector<Point2D>& rail, size_t maxLoopSpan) {
    if (rail.size() < 4) return;

    size_t i = 0;
    while (i + 2 < rail.size()) {
        bool found = false;
        size_t maxJ = std::min(rail.size() - 2, i + maxLoopSpan);
        for (size_t j = maxJ; j >= i + 2; --j) {
            Point2D hit;
            if (IntersectSegments(rail[i], rail[i + 1], rail[j], rail[j + 1], hit)) {
                rail[i + 1] = hit;
                rail.erase(rail.begin() + (i + 2), rail.begin() + (j + 1));
                found = true;
                break;
            }
            if (j == i + 2) break; // j has no sign, so stop before it can go below i + 2
        }
        if (!found) {
            ++i;
        }
    }
}

} // namespace InkInternal
} // namespace Folio
