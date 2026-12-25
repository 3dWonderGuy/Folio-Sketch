// The point clean-up declared in ink_stroke_filter.hpp.

#include "ink_stroke_filter.hpp"
#include <cmath>
#include <algorithm>

namespace Folio {
namespace InkInternal {

// Drops points that would give the outline a kink: repeats, and a first dot swallowed by the next
std::vector<StrokePoint> StrokeFilter::PreFilterPoints(std::span<const StrokePoint> pts) {
    std::vector<StrokePoint> cleanPts;
    if (pts.empty()) return cleanPts;

    cleanPts.reserve(pts.size());

    for (size_t idx = 0; idx < pts.size(); ++idx) {
        const auto& p = pts[idx];
        if (cleanPts.empty()) {
            cleanPts.push_back(p);
            continue;
        }

        auto& prev = cleanPts.back();
        double d = std::hypot(p.x - prev.x, p.y - prev.y);
        double maxR = std::max(static_cast<double>(p.r), static_cast<double>(prev.r));

        // The pen has just landed and this point lies inside the first dot: merge them
        if (cleanPts.size() == 1 && d + p.r <= prev.r) {
            prev.pressure = std::max(prev.pressure, p.pressure);
            continue;
        }

        // The other way round: the first dot lies inside this larger one, so this one replaces it
        if (cleanPts.size() == 1 && d + prev.r <= p.r) {
            prev = p;
            continue;
        }

        // A point must be a little farther on than the last one, and more so for thick lines.
        // Points already kept never change, so the finished part of a line cannot twitch while it
        // is being drawn.
        double minStep = std::max(0.25, maxR * 0.35);

        if (d < minStep) {
            // The line must still end where the pen did, or its end cap falls short. The last point
            // takes the place of the one before it, so no tiny step is left (a start point stays).
            if (idx + 1 == pts.size() && d > 1e-4) {
                if (cleanPts.size() == 1) {
                    cleanPts.push_back(p);
                } else {
                    prev = p;
                }
            }
            continue;
        }

        cleanPts.push_back(p);
    }

    // Lifting the pen can leave a tiny hook backwards at the very end. Drop it when it is shorter
    // than a fifth of the radius.
    while (cleanPts.size() >= 3) {
        double dxIn = cleanPts[cleanPts.size() - 2].x - cleanPts[cleanPts.size() - 3].x;
        double dyIn = cleanPts[cleanPts.size() - 2].y - cleanPts[cleanPts.size() - 3].y;
        double dxOut = cleanPts.back().x - cleanPts[cleanPts.size() - 2].x;
        double dyOut = cleanPts.back().y - cleanPts[cleanPts.size() - 2].y;
        double dLast = std::hypot(dxOut, dyOut);
        if (dLast < cleanPts.back().r * 0.20 && (dxIn * dxOut + dyIn * dyOut <= 0.0)) {
            cleanPts.pop_back();
        } else {
            break;
        }
    }

    return cleanPts;
}

// Goes through the stroke twice: forwards to limit how fast it widens, then backwards to limit how
// fast it narrows
void StrokeFilter::RegularizeRadiusSlope(std::vector<StrokePoint>& pts, double maxSlope) {
    if (pts.size() < 2) return;

    // Forwards: no point may be much wider than the one before
    for (size_t i = 1; i < pts.size(); ++i) {
        double d = std::hypot(pts[i].x - pts[i - 1].x,
                              pts[i].y - pts[i - 1].y);
        double maxAllowedR = pts[i - 1].r + d * maxSlope;
        if (pts[i].r > maxAllowedR) {
            pts[i].r = static_cast<float>(maxAllowedR);
        }
    }

    // Backwards: no point may be much wider than the one after
    for (size_t i = pts.size() - 1; i > 0; --i) {
        double d = std::hypot(pts[i - 1].x - pts[i].x,
                              pts[i - 1].y - pts[i].y);
        double maxAllowedR = pts[i].r + d * maxSlope;
        if (pts[i - 1].r > maxAllowedR) {
            pts[i - 1].r = static_cast<float>(maxAllowedR);
        }
    }
}

} // namespace InkInternal
} // namespace Folio
