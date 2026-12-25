// Pen tips and the ends of a stroke, for outlines: the shape of each tip, where it puts the two
// edges of the stroke, and the cap that joins the edges at each end.

#include "ink_generator_internal.hpp"

namespace Folio {
namespace InkInternal {

// The corners of a pen tip around (0, 0). r is half the stroke width, mm.
std::vector<Point2D> GetNibVertices(CapType capType, double r) {
    std::vector<Point2D> verts;

    switch (capType) {
        case CapType::Square: {
            // Highlighter: about three times as tall as wide, so lines across are thick and lines
            // down are thin
            double hw = r * 0.45;
            double hh = r * 1.3;
            verts = {
                { -hw, -hh }, // Top left
                { +hw, -hh }, // Top right
                { +hw, +hh }, // Bottom right
                { -hw, +hh }  // Bottom left
            };
            break;
        }

        case CapType::Chisel: {
            // Calligraphy: a thin blade slanted at 45 degrees, so a line along the blade is
            // hair-thin and a line across it is thick
            constexpr double angle = M_PI * -0.25;
            double dx = std::cos(angle) * r * 1.3; // Half the length of the blade
            double dy = std::sin(angle) * r * 1.3;
            double nx = -dy * 0.1;                 // Half its thickness, a tenth of that
            double ny =  dx * 0.1;
            verts = {
                { -dx - nx, -dy - ny }, // The two corners at one end
                { +dx - nx, +dy - ny }, // The other end
                { +dx + nx, +dy + ny },
                { -dx + nx, -dy + ny }
            };
            break;
        }

        case CapType::Round:
        default: {
            // A circle, drawn with 32 straight pieces
            constexpr int steps = 32;
            verts.reserve(steps);
            for (int i = 0; i < steps; ++i) {
                double a = (2.0 * M_PI * i) / steps;
                verts.push_back({ std::cos(a) * r, std::sin(a) * r });
            }
            break;
        }
    }
    return verts;
}

// The edges of a stroke are drawn by the outermost points of the moving tip: on the left the corner
// farthest in the direction (nx, ny), on the right the corner farthest the other way
void GetRibbonOffsets(CapType capType, double r, double nx, double ny,
                      Point2D& outLeft, Point2D& outRight) {
    if (capType == CapType::Round) {
        // A circle is the same from every side
        outLeft  = {  nx * r,  ny * r };
        outRight = { -nx * r, -ny * r };
        return;
    }

    // For the other tips, check every corner
    auto verts = GetNibVertices(capType, r);
    Point2D bestLeft = verts[0];
    Point2D bestRight = verts[0];

    // The direction of travel, a quarter turn from (nx, ny)
    double ux = -ny;
    double uy = nx;

    double maxDot = -1e9;
    double minDot = 1e9;
    double maxDotTan = 1e9;
    double minDotTan = 1e9;

    for (const auto& v : verts) {
        // How far the corner sticks out sideways
        double dot = v.x * nx + v.y * ny;
        // How far it is ahead
        double tan = v.x * ux + v.y * uy;

        // Farthest to the left so far
        if (dot > maxDot + 1e-5) {
            maxDot = dot;
            bestLeft = v;
            maxDotTan = tan;
        } else if (std::abs(dot - maxDot) <= 1e-5) {
            // Two corners stick out equally far when the pen moves along a side of the tip. Always
            // take the one behind, so the edge does not jump between them.
            if (tan < maxDotTan) {
                bestLeft = v;
                maxDotTan = tan;
            }
        }

        // Farthest to the right so far
        if (dot < minDot - 1e-5) {
            minDot = dot;
            bestRight = v;
            minDotTan = tan;
        } else if (std::abs(dot - minDot) <= 1e-5) {
            if (tan < minDotTan) {
                bestRight = v;
                minDotTan = tan;
            }
        }
    }

    outLeft  = bestLeft;
    outRight = bestRight;
}

// The two edges may end at different distances from the center. The arc changes its radius evenly
// from one to the other, so there is no step.
void TraceRoundCap(InkPath& path,
                   const StrokePoint& center,
                   const Point2D& startPt,
                   const Point2D& endPt,
                   double ux, double uy) {
    double rStart = std::hypot(startPt.x - center.x, startPt.y - center.y);
    double rEnd   = std::hypot(endPt.x - center.x, endPt.y - center.y);
    if (rStart < 1e-6 && rEnd < 1e-6) {
        // The stroke has tapered to nothing: no arc needed
        path.line_to(endPt.x, endPt.y);
        return;
    }

    // The angles at which the arc starts and ends
    double aStart = std::atan2(startPt.y - center.y, startPt.x - center.x);
    double aEnd   = std::atan2(endPt.y - center.y, endPt.x - center.x);

    // There are two ways round from start to end. The first goes the way angles grow, the second
    // the other way.
    double sweep1 = aEnd - aStart;
    while (sweep1 < 0.0) sweep1 += 2.0 * M_PI;
    while (sweep1 >= 2.0 * M_PI) sweep1 -= 2.0 * M_PI;

    double sweep2 = sweep1 - 2.0 * M_PI;

    // Take the one whose middle points away from the stroke. A cap must bulge outwards.
    double mid1 = aStart + sweep1 * 0.5;
    double dot1 = std::cos(mid1) * ux + std::sin(mid1) * uy;

    double sweep = (dot1 >= 0.0) ? sweep1 : sweep2;
    double absSweep = std::abs(sweep);

    // Next to no arc: a straight line will do
    if (absSweep < 1e-4) {
        path.line_to(endPt.x, endPt.y);
        return;
    }

    // A half circle gets 12 pieces, a smaller arc fewer
    const int arcSteps = std::clamp(static_cast<int>(std::ceil(12.0 * (absSweep / M_PI))), 2, 16);
    for (int i = 1; i < arcSteps; ++i) {
        double t = static_cast<double>(i) / arcSteps;
        double a = aStart + t * sweep;
        double r = rStart + t * (rEnd - rStart);
        path.line_to(center.x + std::cos(a) * r, center.y + std::sin(a) * r);
    }

    path.line_to(endPt.x, endPt.y);
}

// Walks around the corners of the pen tip from one edge to the other, on the side that points away
// from the stroke
void TracePolygonCap(InkPath& path,
                     const StrokePoint& center,
                     const Point2D& startPt,
                     const Point2D& endPt,
                     double ux, double uy,
                     CapType capType) {
    auto verts = GetNibVertices(capType, center.r);
    if (verts.empty()) {
        path.line_to(endPt.x, endPt.y);
        return;
    }

    // Measure from the center of the tip, like the corners
    Point2D startRel = { startPt.x - center.x, startPt.y - center.y };
    Point2D endRel   = { endPt.x - center.x,   endPt.y - center.y };

    // Find the corner nearest to each edge
    int startIdx = 0, endIdx = 0;
    double minDStart = 1e9, minDEnd = 1e9;
    for (int i = 0; i < static_cast<int>(verts.size()); ++i) {
        double ds = std::hypot(verts[i].x - startRel.x, verts[i].y - startRel.y);
        double de = std::hypot(verts[i].x - endRel.x,   verts[i].y - endRel.y);
        if (ds < minDStart) { minDStart = ds; startIdx = i; }
        if (de < minDEnd)   { minDEnd = de;   endIdx = i; }
    }

    // The same corner for both: a straight line will do
    if (startIdx == endIdx) {
        path.line_to(endPt.x, endPt.y);
        return;
    }

    const int K = static_cast<int>(verts.size());

    // The corners passed when walking one way round, and the other way
    std::vector<int> pathCCW;
    for (int idx = (startIdx + 1) % K; idx != endIdx; idx = (idx + 1) % K) {
        pathCCW.push_back(idx);
    }

    std::vector<int> pathCW;
    for (int idx = (startIdx - 1 + K) % K; idx != endIdx; idx = (idx - 1 + K) % K) {
        pathCW.push_back(idx);
    }

    // How far the corners on a route point outwards, on average. A route without corners always
    // loses.
    auto evalProj = [&](const std::vector<int>& p) -> double {
        if (p.empty()) return -1e9;
        double sum = 0.0;
        for (int idx : p) {
            sum += (verts[idx].x - startRel.x) * ux + (verts[idx].y - startRel.y) * uy;
        }
        return sum / static_cast<double>(p.size());
    };

    double projCCW = evalProj(pathCCW);
    double projCW  = evalProj(pathCW);

    const auto& chosenPath = (projCCW >= projCW) ? pathCCW : pathCW;
    for (int idx : chosenPath) {
        path.line_to(center.x + verts[idx].x, center.y + verts[idx].y);
    }
    path.line_to(endPt.x, endPt.y);
}

} // namespace InkInternal

// A tap has no direction, so it is simply the whole pen tip
InkPath InkGenerator::TraceCap(const StrokePoint& pt, CapType capType) {
    InkPath path;
    auto verts = InkInternal::GetNibVertices(capType, pt.r);
    if (verts.empty()) return path;

    path.move_to(pt.x + verts[0].x, pt.y + verts[0].y);
    for (size_t i = 1; i < verts.size(); ++i) {
        path.line_to(pt.x + verts[i].x, pt.y + verts[i].y);
    }
    path.close();
    return path;
}

// Works out which way is outwards, then draws a round or an angular end
void InkGenerator::TraceCap(InkPath& path,
                            const StrokePoint& center,
                            const Point2D& leftPt,
                            const Point2D& rightPt,
                            CapType capType,
                            bool isTail,
                            double dirX,
                            double dirY) {
    // The outline runs forwards along the left edge and back along the right. So the end cap goes
    // from left to right, and the start cap from right to left.
    const Point2D& startPt = isTail ? leftPt : rightPt;
    const Point2D& endPt   = isTail ? rightPt : leftPt;

    // The straight line between the two edges
    double vx = endPt.x - startPt.x;
    double vy = endPt.y - startPt.y;
    double vLen = std::hypot(vx, vy);

    if (vLen < 1e-7 || center.r < 1e-6) {
        // The edges already meet
        path.line_to(endPt.x, endPt.y);
        return;
    }

    // Straight across that line. The caller's direction decides which of the two sides is outwards.
    double ux =  vy / vLen;
    double uy = -vx / vLen;

    if ((dirX != 0.0 || dirY != 0.0) && (ux * dirX + uy * dirY < 0.0)) {
        ux = -ux;
        uy = -uy;
    }

    if (capType == CapType::Square || capType == CapType::Chisel) {
        InkInternal::TracePolygonCap(path, center, startPt, endPt, ux, uy, capType);
    } else {
        InkInternal::TraceRoundCap(path, center, startPt, endPt, ux, uy);
    }
}

} // namespace Folio
