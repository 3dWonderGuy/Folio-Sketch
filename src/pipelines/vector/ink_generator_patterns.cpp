// Outlines of dotted, dashed and dash-dot lines.
//
// Everything is measured along the line, not per point: the pen leaves more points where it moves
// slowly, and the pattern must stay even there. Lengths grow with the stroke's radius, so a thick
// line has long dashes and wide gaps.

#include "pipelines/vector/ink_generator.hpp"

#include <vector>
#include <cmath>
#include <algorithm>

namespace Folio {
namespace {

// A line that can be asked for the point at any distance from its start, in mm. Keeps a reference to
// the points, so it must not outlive them. Needs at least one point.
class MeasuredLine {
public:
    explicit MeasuredLine(const std::vector<StrokePoint>& pts) : m_pts(pts), m_distance(pts.size(), 0.0) {
        for (size_t i = 1; i < pts.size(); ++i) {
            m_distance[i] = m_distance[i - 1] + std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
        }
        float sum = 0.0f;
        for (const auto& pt : pts) sum += pt.r;
        m_averageRadius = sum / static_cast<float>(pts.size());
    }

    [[nodiscard]] double Length() const { return m_distance.back(); }
    [[nodiscard]] double AverageRadius() const { return m_averageRadius; }
    [[nodiscard]] const StrokePoint& Start() const { return m_pts.front(); }

    // The point at this distance, which usually lies between two of the stroke's own points
    [[nodiscard]] StrokePoint At(double distance) const {
        distance = std::clamp(distance, 0.0, Length());
        const size_t next = FirstAfter(distance);
        if (next >= m_pts.size()) return m_pts.back();
        const StrokePoint& a = m_pts[next - 1];
        const StrokePoint& b = m_pts[next];

        // How far from a to b, 0 to 1
        const double span = m_distance[next] - m_distance[next - 1];
        const double t = span > 1e-7 ? std::clamp((distance - m_distance[next - 1]) / span, 0.0, 1.0) : 0.0;
        const float tf = static_cast<float>(t);
        return StrokePoint(a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.r + tf * (b.r - a.r),
                           a.pressure + tf * (b.pressure - a.pressure));
    }

    // The piece between two distances. It keeps the points in between, so it follows the curve.
    [[nodiscard]] std::vector<StrokePoint> Piece(double from, double to) const {
        std::vector<StrokePoint> piece{At(from)};
        for (size_t i = FirstAfter(from); i < m_pts.size() && m_distance[i] < to; ++i) piece.push_back(m_pts[i]);
        piece.push_back(At(to));
        return piece;
    }

private:
    // The first of the stroke's points that lies beyond this distance. Never the very first point,
    // which is at 0.
    [[nodiscard]] size_t FirstAfter(double distance) const {
        return static_cast<size_t>(std::upper_bound(m_distance.begin(), m_distance.end(), distance) -
                                   m_distance.begin());
    }

    const std::vector<StrokePoint>& m_pts;
    std::vector<double> m_distance; // From the start of the line to each point, mm
    double m_averageRadius = 0.0;   // Dash lengths follow this, so they stay the same along the line
};

constexpr double kNoDot = -1.0;

// Draws dashes of dashLength, one every cycleLength, each with round ends. dotAt is where in the
// cycle a dot goes, or kNoDot.
InkPath BuildDashes(const MeasuredLine& line, double dashLength, double cycleLength, double dotAt) {
    InkPath path;
    // All points on one spot: a single dot
    if (line.Length() < 1e-5) {
        path.addCircle(line.Start().x, line.Start().y, line.Start().r);
        return path;
    }
    for (double start = 0.0; start < line.Length(); start += cycleLength) {
        const double end = std::min(line.Length(), start + dashLength);
        path.add_path(InkGenerator::BuildSolidRibbon(line.Piece(start, end)));

        // The dot, when there is still line left for it
        if (dotAt != kNoDot && start + dotAt <= line.Length()) {
            const StrokePoint dot = line.At(start + dotAt);
            path.addCircle(dot.x, dot.y, dot.r);
        }
    }
    return path;
}

} // namespace


// Calls the function for each pattern
InkPath InkGenerator::ApplyDiscontinuousPattern(const std::vector<StrokePoint>& pts,
                                               StrokePattern pattern) {
    switch (pattern) {
        case StrokePattern::Dotted:
            return BuildDottedPattern(pts);
        case StrokePattern::Dashed:
            return BuildDashedPattern(pts);
        case StrokePattern::DashDot:
            return BuildDashDotPattern(pts);
        case StrokePattern::Solid:
        default:
            return BuildSolidRibbon(pts);
    }
}

// A circle every 4.4 radii along the line, at least 0.6 mm apart
InkPath InkGenerator::BuildDottedPattern(const std::vector<StrokePoint>& pts) {
    InkPath path;
    if (pts.empty()) return path;
    if (pts.size() == 1) {
        path.addCircle(pts[0].x, pts[0].y, pts[0].r);
        return path;
    }

    // Both measured along the line from its start, mm: where the next dot goes, and how far the
    // finished pieces reach
    double nextDotDist = 0.0;
    double distAccum = 0.0;

    for (size_t i = 0; i < pts.size() - 1; ++i) {
        const auto& p0 = pts[i];
        const auto& p1 = pts[i + 1];
        double dx = p1.x - p0.x;
        double dy = p1.y - p0.y;
        double segLen = std::hypot(dx, dy);
        if (segLen < 1e-7) continue;

        // Place every dot that falls on this piece. t is how far along the piece it is, 0 to 1.
        while (nextDotDist <= distAccum + segLen) {
            double t = (nextDotDist - distAccum) / segLen;
            t = std::clamp(t, 0.0, 1.0);
            double dotX = p0.x + t * dx;
            double dotY = p0.y + t * dy;
            float dotR = p0.r + static_cast<float>(t) * (p1.r - p0.r);
            double r = dotR;
            path.addCircle(dotX, dotY, r);

            double spacing = std::max(0.6, (double)dotR * 4.4);
            nextDotDist += spacing;
        }
        distAccum += segLen;
    }
    // All points on one spot: a single dot
    if (path.is_empty() && !pts.empty()) {
        double r = pts[0].r;
        path.addCircle(pts[0].x, pts[0].y, r);
    }
    return path;
}

// Dash, gap, and so on
InkPath InkGenerator::BuildDashedPattern(const std::vector<StrokePoint>& pts) {
    if (pts.empty()) return {};
    const MeasuredLine line(pts);
    const double dash = std::max(1.8, line.AverageRadius() * 8.0);
    const double gap  = std::max(1.2, line.AverageRadius() * 4.5);
    return BuildDashes(line, dash, dash + gap, kNoDot);
}

// Dash, gap, dot, gap, and so on
InkPath InkGenerator::BuildDashDotPattern(const std::vector<StrokePoint>& pts) {
    if (pts.empty()) return {};
    const MeasuredLine line(pts);
    const double dash = std::max(2.0, line.AverageRadius() * 9.0);
    const double gap  = std::max(1.0, line.AverageRadius() * 3.5);
    return BuildDashes(line, dash, dash + gap + gap, dash + gap);
}

} // namespace Folio

