/**
 * =========================================================================================
 * @file src/engine/post_processing/shape_recognizer.cpp
 * @brief Geometric Classification, Fitting, and Synthetic Stroke Point Generation
 * =========================================================================================
 */

#include "engine/post_processing/shape_recognizer.hpp"

#include <algorithm>
#include <cmath>

namespace Folio {
namespace {

constexpr double kPi = 3.14159265358979323846;

/// An outline reduced to its own frame: centred, each axis scaled to unit deviation
struct Outline {
    std::vector<Point2D> points; ///< evenly spaced by arc length, normalized
    double cx = 0.0, cy = 0.0, sx = 1.0, sy = 1.0;
};

/// Evenly spaced samples along a closed polygon
std::vector<Point2D> Resample(const std::vector<Point2D>& v, size_t count) {
    double total = 0.0;
    for (size_t i = 0; i < v.size(); ++i) {
        total += std::hypot(v[(i + 1) % v.size()].x - v[i].x, v[(i + 1) % v.size()].y - v[i].y);
    }
    std::vector<Point2D> out;
    out.reserve(count);
    double before = 0.0;
    for (size_t i = 0; i < v.size() && out.size() < count; ++i) {
        const Point2D a = v[i], b = v[(i + 1) % v.size()];
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        while (out.size() < count && total * static_cast<double>(out.size()) / count <= before + length + 1e-9) {
            const double t = length > 1e-9 ? (total * static_cast<double>(out.size()) / count - before) / length : 0.0;
            out.emplace_back(a.x + t * (b.x - a.x), a.y + t * (b.y - a.y));
        }
        before += length;
    }
    return out;
}

/// Normalizes points after turning them by -angle
Outline Normalize(const std::vector<Point2D>& points, double angle) {
    Outline o;
    for (const auto& p : points) {
        o.cx += p.x;
        o.cy += p.y;
    }
    o.cx /= static_cast<double>(points.size());
    o.cy /= static_cast<double>(points.size());
    const double c = std::cos(angle), s = std::sin(angle);
    o.points.reserve(points.size());
    double xx = 0.0, yy = 0.0;
    for (const auto& p : points) {
        const double dx = p.x - o.cx, dy = p.y - o.cy;
        o.points.emplace_back(dx * c + dy * s, -dx * s + dy * c);
        xx += o.points.back().x * o.points.back().x;
        yy += o.points.back().y * o.points.back().y;
    }
    o.sx = std::max(1e-6, std::sqrt(xx / static_cast<double>(points.size())));
    o.sy = std::max(1e-6, std::sqrt(yy / static_cast<double>(points.size())));
    for (auto& p : o.points) p = Point2D(p.x / o.sx, p.y / o.sy);
    return o;
}

/// Mean nearest-point distance, both ways, so a partial or extra outline scores badly
double Mismatch(const std::vector<Point2D>& a, const std::vector<Point2D>& b) {
    const auto oneWay = [](const std::vector<Point2D>& from, const std::vector<Point2D>& to) {
        double sum = 0.0;
        for (const auto& p : from) {
            double best = 1e18;
            for (const auto& q : to) {
                const double dx = p.x - q.x, dy = p.y - q.y;
                best = std::min(best, dx * dx + dy * dy);
            }
            sum += std::sqrt(best);
        }
        return sum / static_cast<double>(from.size());
    };
    return 0.5 * (oneWay(a, b) + oneWay(b, a));
}

struct Template {
    std::vector<Point2D> vertices;
    Outline outline;
};

Template MakeTemplate(std::vector<Point2D> vertices) {
    Template t;
    t.outline = Normalize(Resample(vertices, 64), 0.0);
    t.vertices = std::move(vertices);
    return t;
}

/// Screen coordinates: y grows downwards, so "up" is negative y
Point2D Polar(double radius, double turns) {
    const double a = 2.0 * kPi * turns - kPi / 2.0;
    return Point2D(radius * std::cos(a), radius * std::sin(a));
}

struct Match {
    const Template* shape = nullptr;
    double mismatch = 1e9;
    double angle = 0.0;
    Outline stroke;
};

/// Best rotation of one template against the stroke: a coarse sweep, then refined around the winner
Match Fit(const std::vector<Point2D>& stroke, const Template& shape, bool keepProportions) {
    Match best;
    const auto attempt = [&](int deg) {
        const double angle = deg * kPi / 180.0;
        Outline o = Normalize(stroke, angle);
        // Reject a heavily squashed match: that is some other shape
        const double squash = (o.sx / o.sy) / (shape.outline.sx / shape.outline.sy);
        if (keepProportions && (squash < 0.7 || squash > 1.4)) return false;
        const double m = Mismatch(o.points, shape.outline.points);
        if (m >= best.mismatch) return false;
        best = { &shape, m, angle, std::move(o) };
        return true;
    };
    int centre = 0;
    for (int deg = -180; deg < 180; deg += 12) {
        if (attempt(deg)) centre = deg;
    }
    for (const int step : { 4, 2 }) {
        const int from = centre;
        for (const int deg : { from - 2 * step, from - step, from + step, from + 2 * step }) {
            if (attempt(deg)) centre = deg;
        }
    }
    return best;
}

/// The template at the stroke's place, size and angle, with its proportions made exact
void Emit(const Match& match, double angle, float radius, std::vector<StrokePoint>& out) {
    const Outline& t = match.shape->outline;
    const double scale = 0.5 * (match.stroke.sx / t.sx + match.stroke.sy / t.sy);
    const double c = std::cos(angle), s = std::sin(angle);
    const auto place = [&](const Point2D& v) {
        const double x = (v.x - t.cx) * scale, y = (v.y - t.cy) * scale;
        return Point2D(match.stroke.cx + x * c - y * s, match.stroke.cy + x * s + y * c);
    };
    const auto& v = match.shape->vertices;
    for (size_t i = 0; i <= v.size(); ++i) {
        const Point2D p = place(v[i % v.size()]);
        out.emplace_back(p.x, p.y, radius);
    }
}

/// Pentagon, star and heart: matched by outline, because corner counting cannot tell them apart
bool MatchTemplates(const std::vector<Point2D>& stroke, const std::vector<Point2D>& polygon,
                    const InkingConfig::ShapeSnapping& snap, float radius, ShapeRecognitionResult& result) {
    static const std::vector<std::pair<RecognizedShapeType, Template>> kTemplates = [] {
        std::vector<Point2D> pentagon, star, pentagram, heart, circle;
        for (int i = 0; i < 5; ++i) pentagon.push_back(Polar(1.0, i / 5.0));
        for (int i = 0; i < 10; ++i) star.push_back(Polar(i % 2 == 0 ? 1.0 : 0.4, i / 10.0));
        for (int i = 0; i < 5; ++i) pentagram.push_back(Polar(1.0, i * 2 / 5.0));
        for (int i = 0; i < 48; ++i) {
            const double a = 2.0 * kPi * i / 48.0;
            const double s = std::sin(a);
            heart.emplace_back(16.0 * s * s * s / 17.0,
                               -(13.0 * std::cos(a) - 5.0 * std::cos(2 * a) - 2.0 * std::cos(3 * a) - std::cos(4 * a)) / 17.0);
            circle.push_back(Polar(1.0, i / 48.0));
        }
        std::vector<std::pair<RecognizedShapeType, Template>> all;
        all.emplace_back(RecognizedShapeType::Circle, MakeTemplate(circle)); // the rival, never emitted
        all.emplace_back(RecognizedShapeType::Pentagon, MakeTemplate(pentagon));
        all.emplace_back(RecognizedShapeType::Star, MakeTemplate(star));
        all.emplace_back(RecognizedShapeType::Star, MakeTemplate(pentagram));
        all.emplace_back(RecognizedShapeType::Heart, MakeTemplate(heart));
        return all;
    }();

    const std::vector<Point2D> samples = Resample(stroke, 48);
    // Allowed to be squashed, so this also covers ellipses
    const double roundMismatch = Fit(samples, kTemplates.front().second, false).mismatch;
    // How well the corners already found explain the stroke (triangle or quadrilateral)
    double cornerMismatch = 1e9;
    if (polygon.size() == 3 || polygon.size() == 4) {
        cornerMismatch = Mismatch(Normalize(samples, 0.0).points, Normalize(Resample(polygon, 64), 0.0).points);
    }

    Match best;
    RecognizedShapeType type = RecognizedShapeType::None;
    float confidence = 0.0f;
    for (size_t i = 1; i < kTemplates.size(); ++i) {
        const RecognizedShapeType candidate = kTemplates[i].first;
        const float tolerance = candidate == RecognizedShapeType::Pentagon ? snap.pentagonFitTolerance
                              : candidate == RecognizedShapeType::Star     ? snap.starFitTolerance
                                                                           : snap.heartFitTolerance;
        if (tolerance <= 0.0f) continue;
        Match m = Fit(samples, kTemplates[i].second, true);
        if (m.mismatch > tolerance || m.mismatch >= best.mismatch) continue;
        if (m.mismatch > 0.75 * roundMismatch || m.mismatch > 0.8 * cornerMismatch) continue;
        best = std::move(m);
        type = candidate;
        confidence = std::clamp(1.0f - static_cast<float>(best.mismatch) / tolerance, 0.0f, 1.0f);
    }
    if (type == RecognizedShapeType::None) return false;

    // Straighten: a pentagon or star may rest on any of its five sides, a heart only upright
    double angle = best.angle;
    const double step = type == RecognizedShapeType::Heart ? 2.0 * kPi : 2.0 * kPi / 10.0;
    const double nearest = std::round(angle / step) * step;
    if (std::abs(angle - nearest) <= snap.axisSnapAngleDeg * kPi / 180.0) angle = nearest;

    result.type = type;
    result.confidence = confidence;
    Emit(best, angle, radius, result.syntheticPoints);
    return true;
}

/// Makes a nearly right triangle exactly right. The corner nearest 90 deg moves onto the circle
/// whose diameter is the opposite side, where every corner is a right angle.
bool SnapRightTriangle(std::vector<StrokePoint>& v, const InkingConfig::ShapeSnapping& snap) {
    size_t corner = 0;
    double bestDeviation = 1e9;
    for (size_t i = 0; i < 3; ++i) {
        const auto &a = v[(i + 2) % 3], &b = v[i], &c = v[(i + 1) % 3];
        const double ax = a.x - b.x, ay = a.y - b.y, cx = c.x - b.x, cy = c.y - b.y;
        const double deg = std::acos(std::clamp((ax * cx + ay * cy) / std::max(1e-9, std::hypot(ax, ay) * std::hypot(cx, cy)),
                                                -1.0, 1.0)) * 180.0 / kPi;
        if (std::abs(deg - 90.0) < bestDeviation) {
            bestDeviation = std::abs(deg - 90.0);
            corner = i;
        }
    }
    if (bestDeviation > snap.rightTriangleToleranceDeg) return false;

    StrokePoint& r = v[corner];
    StrokePoint &a = v[(corner + 2) % 3], &c = v[(corner + 1) % 3];
    const double mx = 0.5 * (a.x + c.x), my = 0.5 * (a.y + c.y);
    const double half = 0.5 * std::hypot(c.x - a.x, c.y - a.y);
    const double d = std::max(1e-9, std::hypot(r.x - mx, r.y - my));
    r.x = mx + (r.x - mx) / d * half;
    r.y = my + (r.y - my) / d * half;

    // Axis snap: turn the whole triangle so the legs sit level and upright
    const double leg = std::atan2(a.y - r.y, a.x - r.x);
    const double turn = std::round(leg / (kPi / 4.0)) * (kPi / 4.0) - leg;
    if (std::abs(turn) <= snap.axisSnapAngleDeg * kPi / 180.0) {
        for (StrokePoint* p : { &a, &c }) {
            const double dx = p->x - r.x, dy = p->y - r.y;
            p->x = r.x + dx * std::cos(turn) - dy * std::sin(turn);
            p->y = r.y + dx * std::sin(turn) + dy * std::cos(turn);
        }
    }
    return true;
}

} // namespace

ShapeRecognitionResult ShapeRecognizer::ClassifyAndFit(
    const std::vector<StrokePoint>& points,
    const InkingConfig& config)
{
    ShapeRecognitionResult result;
    if (points.size() < 2) return result;

    const auto& snap = config.shapeSnapping;

    // Compute average stroke radius and arc length
    float avgRadius = 0.0f;
    for (const auto& pt : points) {
        avgRadius += pt.r;
    }
    avgRadius /= static_cast<float>(points.size());

    float totalArcLength = 0.0f;
    for (size_t i = 1; i < points.size(); ++i) {
        totalArcLength += std::hypot(points[i].x - points[i - 1].x,
                                     points[i].y - points[i - 1].y);
    }

    const auto& pStart = points.front();
    const auto& pEnd = points.back();
    float endToEndDist = std::hypot(pEnd.x - pStart.x, pEnd.y - pStart.y);

    // Check closed loop condition:
    // Allow either the fixed mm gap OR a gap up to 10% of the stroke's total arc length,
    // so large zoomed-out shapes (e.g. a house-scale circle) still close cleanly.
    const float effectiveClosureGap = std::max(snap.loopClosureGapMm, totalArcLength * 0.10f);
    bool isClosed = (endToEndDist <= effectiveClosureGap) && (totalArcLength > snap.loopClosureGapMm * 2.0f);

    // 1. OPEN STROKE: Test Straight Line
    if (!isClosed) {
        // A perfectly straight stroke has a path length equal to the straight distance
        // between its endpoints. Any wobble or curve makes the path longer.
        //   totalArcLength = length of the path the pen actually traveled
        //   endToEndDist   = straight-line distance from first to last point
        // The tuner (lineStraightnessRatio) is how much longer the path may be, as a fraction
        // of the endpoint distance (0.02 = path may be up to 2% longer than the straight chord).
        // Being a ratio, it behaves the same for short and long strokes.
        float lineDx = pEnd.x - pStart.x;
        float lineDy = pEnd.y - pStart.y;

        if (endToEndDist > 1e-4f) {
            float excessRatio = (totalArcLength - endToEndDist) / endToEndDist;

            if (excessRatio <= snap.lineStraightnessRatio) {
                result.type = RecognizedShapeType::Line;
                result.isClosed = false;
                result.confidence = std::clamp(1.0f - (excessRatio / std::max(1e-4f, snap.lineStraightnessRatio)), 0.0f, 1.0f);

                result.syntheticPoints.emplace_back(pStart.x, pStart.y, avgRadius);
                result.syntheticPoints.emplace_back(pEnd.x, pEnd.y, avgRadius);
                return result;
            }
        }

        return result; // Open non-straight curve (or degenerate zero-length stroke)
    }

    // 2. CLOSED STROKES: Circle, Ellipse, Triangle, Rectangle, Square
    result.isClosed = true;

    // Compute 2D axis-aligned bounding box and centroid
    double minX = points[0].x, maxX = points[0].x;
    double minY = points[0].y, maxY = points[0].y;
    double cx = 0.0, cy = 0.0;

    for (const auto& pt : points) {
        minX = std::min(minX, pt.x);
        maxX = std::max(maxX, pt.x);
        minY = std::min(minY, pt.y);
        maxY = std::max(maxY, pt.y);
        cx += pt.x;
        cy += pt.y;
    }
    cx /= static_cast<double>(points.size());
    cy /= static_cast<double>(points.size());

    float bboxW = static_cast<float>(std::max(0.01, maxX - minX));
    float bboxH = static_cast<float>(std::max(0.01, maxY - minY));

    // Resample to 64 equal-arc-length points so slow/dense regions don't bias any fit.
    constexpr size_t kResampleCount = 64;
    std::vector<Point2D> resampled;
    resampled.reserve(kResampleCount);
    {
        const double step = static_cast<double>(totalArcLength) / static_cast<double>(kResampleCount - 1);
        resampled.emplace_back(points[0].x, points[0].y);
        double accum = 0.0;
        double nextTarget = step;
        for (size_t i = 1; i < points.size() && resampled.size() < kResampleCount; ++i) {
            const double dx = points[i].x - points[i - 1].x;
            const double dy = points[i].y - points[i - 1].y;
            const double segLen = std::hypot(dx, dy);
            while (accum + segLen >= nextTarget && resampled.size() < kResampleCount) {
                const double t = (segLen > 1e-9) ? (nextTarget - accum) / segLen : 0.0;
                resampled.emplace_back(points[i - 1].x + t * dx, points[i - 1].y + t * dy);
                nextTarget += step;
            }
            accum += segLen;
        }
        while (resampled.size() < kResampleCount) {
            resampled.emplace_back(points.back().x, points.back().y);
        }
    }

    // --- Candidate 1: Polygon (Triangle, Square, Rectangle, Diamond, Quad) ---
    // Use pure distance-based RDP (maxTurnDeg = 180) so slightly rounded corners or bowed
    // edges don't spawn extra vertices, then prune near-collinear vertices.
    std::vector<StrokePoint> polygonVertices = StrokePostProcessor::Simplify(
        points,
        /*toleranceMm=*/std::max(1.0f, 0.05f * std::max(bboxW, bboxH)),
        /*maxTurnDeg=*/180.0f,
        /*radiusTolerance=*/10.0f);

    // Remove redundant duplicate endpoint in closed loop
    if (polygonVertices.size() >= 2) {
        float d = std::hypot(polygonVertices.back().x - polygonVertices.front().x,
                             polygonVertices.back().y - polygonVertices.front().y);
        if (d <= effectiveClosureGap) {
            polygonVertices.pop_back();
        }
    }

    // Prune vertices whose interior angle is nearly straight (not a real corner)
    bool pruned = true;
    while (pruned && polygonVertices.size() > 3) {
        pruned = false;
        const size_t m = polygonVertices.size();
        for (size_t i = 0; i < m; ++i) {
            const auto& prev = polygonVertices[(i + m - 1) % m];
            const auto& curr = polygonVertices[i];
            const auto& next = polygonVertices[(i + 1) % m];
            double ax = prev.x - curr.x, ay = prev.y - curr.y;
            double bx = next.x - curr.x, by = next.y - curr.y;
            double la = std::hypot(ax, ay), lb = std::hypot(bx, by);
            if (la > 1e-4 && lb > 1e-4) {
                double cosTheta = std::clamp((ax * bx + ay * by) / (la * lb), -1.0, 1.0);
                float interiorDeg = static_cast<float>(std::acos(cosTheta) * 180.0 / 3.14159265358979323846);
                // Turn angle = 180 - interiorDeg; if turn < threshold, it's not a sharp corner
                if ((180.0f - interiorDeg) < snap.polygonCornerAngleThresholdDeg) {
                    polygonVertices.erase(polygonVertices.begin() + static_cast<ptrdiff_t>(i));
                    pruned = true;
                    break;
                }
            }
        }
    }

    const size_t cornerCount = polygonVertices.size();

    {
        std::vector<Point2D> stroke, polygon;
        stroke.reserve(points.size());
        for (const auto& p : points) stroke.emplace_back(p.x, p.y);
        for (const auto& p : polygonVertices) polygon.emplace_back(p.x, p.y);
        if (MatchTemplates(stroke, polygon, snap, avgRadius, result)) return result;
    }
    float polyRmsErr = 1e9f;
    RecognizedShapeType polyType = RecognizedShapeType::None;

    if (cornerCount == 3 || cornerCount == 4) {
        // Compute normalized RMS distance from resampled points to nearest polygon edge
        const float charSize = std::max(0.1f, 0.5f * (bboxW + bboxH));
        double sumSq = 0.0;
        for (const auto& p : resampled) {
            double minEdgeDistSq = 1e18;
            for (size_t e = 0; e < cornerCount; ++e) {
                const auto& a = polygonVertices[e];
                const auto& b = polygonVertices[(e + 1) % cornerCount];
                const double ex = b.x - a.x;
                const double ey = b.y - a.y;
                const double lenSq = ex * ex + ey * ey;
                double t = 0.0;
                if (lenSq > 1e-9) {
                    t = std::clamp(((p.x - a.x) * ex + (p.y - a.y) * ey) / lenSq, 0.0, 1.0);
                }
                const double dx = p.x - (a.x + t * ex);
                const double dy = p.y - (a.y + t * ey);
                minEdgeDistSq = std::min(minEdgeDistSq, dx * dx + dy * dy);
            }
            sumSq += minEdgeDistSq;
        }
        polyRmsErr = static_cast<float>(std::sqrt(sumSq / static_cast<double>(resampled.size()))) / charSize;

        if (cornerCount == 3) {
            polyType = RecognizedShapeType::Triangle;
        } else {
            // 4-Corner Promotion Hierarchy:
            //   Edge case: Trapezoid (Quadrilateral) if one pair of opposite sides is parallel
            //              AND one side is much shorter (< 75%) than its opposite.
            //   Base:      Parallelogram (Quadrilateral) / Diamond (equal sides, non-90 deg)
            //   Promote 1: Rectangle (corners within rectAngleToleranceDeg of 90 deg)
            //   Promote 2: Square (Rectangle with equal sides within circleAspectTolerance)
            float edgeLen[4];
            double edgeDx[4], edgeDy[4];
            float minEdge = 1e9f, maxEdge = 0.0f;
            for (size_t e = 0; e < 4; ++e) {
                const auto& a = polygonVertices[e];
                const auto& b = polygonVertices[(e + 1) % 4];
                edgeDx[e] = b.x - a.x;
                edgeDy[e] = b.y - a.y;
                edgeLen[e] = static_cast<float>(std::hypot(edgeDx[e], edgeDy[e]));
                minEdge = std::min(minEdge, edgeLen[e]);
                maxEdge = std::max(maxEdge, edgeLen[e]);
            }
            float edgeAspectDiff = (maxEdge > 1e-4f) ? (maxEdge - minEdge) / maxEdge : 1.0f;
            bool equalSides = (edgeAspectDiff <= snap.circleAspectTolerance);

            // Check corner angles (how close to 90 degrees)
            float maxAngleDevDeg = 0.0f;
            for (size_t e = 0; e < 4; ++e) {
                const auto& prev = polygonVertices[(e + 3) % 4];
                const auto& curr = polygonVertices[e];
                const auto& next = polygonVertices[(e + 1) % 4];
                double ax = prev.x - curr.x, ay = prev.y - curr.y;
                double bx = next.x - curr.x, by = next.y - curr.y;
                double la = std::hypot(ax, ay), lb = std::hypot(bx, by);
                if (la > 1e-4 && lb > 1e-4) {
                    double cosTheta = std::clamp((ax * bx + ay * by) / (la * lb), -1.0, 1.0);
                    float deg = static_cast<float>(std::acos(cosTheta) * 180.0 / 3.14159265358979323846);
                    maxAngleDevDeg = std::max(maxAngleDevDeg, std::abs(deg - 90.0f));
                }
            }
            bool rightAngles = (maxAngleDevDeg <= snap.rectAngleToleranceDeg);

            // Trapezoid edge-case check: one pair of opposite sides parallel (< 12 deg)
            // and clearly unequal (< 75% length ratio)
            auto IsTrapezoidPair = [&](size_t e0, size_t e1) -> bool {
                if (edgeLen[e0] < 1e-4f || edgeLen[e1] < 1e-4f) return false;
                // Opposite edges in a loop point in opposite directions, so negate e1
                double dot = -(edgeDx[e0] * edgeDx[e1] + edgeDy[e0] * edgeDy[e1]);
                double cosP = std::clamp(dot / (edgeLen[e0] * edgeLen[e1]), -1.0, 1.0);
                float angleDeg = static_cast<float>(std::acos(cosP) * 180.0 / 3.14159265358979323846);
                float lenRatio = std::min(edgeLen[e0], edgeLen[e1]) / std::max(edgeLen[e0], edgeLen[e1]);
                return (angleDeg <= 12.0f) && (lenRatio < 0.75f);
            };
            bool isTrapezoid = IsTrapezoidPair(0, 2) || IsTrapezoidPair(1, 3);

            // Parallelogram: both pairs of opposite sides parallel and about as long as each other
            auto IsParallelPair = [&](size_t e0, size_t e1) -> bool {
                if (edgeLen[e0] < 1e-4f || edgeLen[e1] < 1e-4f) return false;
                const double dot = -(edgeDx[e0] * edgeDx[e1] + edgeDy[e0] * edgeDy[e1]);
                const double cosP = std::clamp(dot / (edgeLen[e0] * edgeLen[e1]), -1.0, 1.0);
                const float ratio = std::min(edgeLen[e0], edgeLen[e1]) / std::max(edgeLen[e0], edgeLen[e1]);
                return std::acos(cosP) * 180.0 / 3.14159265358979323846 <= 14.0 && ratio >= 0.75f;
            };

            if (rightAngles && !isTrapezoid) {
                polyType = equalSides ? RecognizedShapeType::Square : RecognizedShapeType::Rectangle;
            } else if (IsParallelPair(0, 2) && IsParallelPair(1, 3)) {
                polyType = RecognizedShapeType::Parallelogram;
            } else {
                polyType = RecognizedShapeType::Quadrilateral;
            }
        }
    }

    // --- Kåsa Least-Squares Circle Fit ---
    // Solves for center (kCx, kCy) and radius kR minimizing sum((x-cx)^2 + (y-cy)^2 - R^2)^2
    double meanX = 0.0, meanY = 0.0;
    for (const auto& p : resampled) {
        meanX += p.x;
        meanY += p.y;
    }
    meanX /= static_cast<double>(resampled.size());
    meanY /= static_cast<double>(resampled.size());

    double suu = 0.0, suv = 0.0, svv = 0.0;
    double suuu = 0.0, suvv = 0.0, svvv = 0.0, svuu = 0.0;
    for (const auto& p : resampled) {
        const double u = p.x - meanX;
        const double v = p.y - meanY;
        const double uu = u * u;
        const double vv = v * v;
        suu += uu;
        suv += u * v;
        svv += vv;
        suuu += uu * u;
        suvv += u * vv;
        svvv += vv * v;
        svuu += vv * u;
    }

    const double det = suu * svv - suv * suv;
    float circleRmsErr = 1e9f;
    float kasaCx = static_cast<float>(meanX);
    float kasaCy = static_cast<float>(meanY);
    float kasaR = 0.0f;

    if (std::abs(det) > 1e-9) {
        const double rhs1 = 0.5 * (suuu + suvv);
        const double rhs2 = 0.5 * (svvv + svuu);
        const double uc = (rhs1 * svv - rhs2 * suv) / det;
        const double vc = (suu * rhs2 - suv * rhs1) / det;
        kasaCx = static_cast<float>(meanX + uc);
        kasaCy = static_cast<float>(meanY + vc);
        kasaR  = static_cast<float>(std::sqrt(uc * uc + vc * vc + (suu + svv) / static_cast<double>(resampled.size())));

        if (kasaR > 1e-3f) {
            double sumSq = 0.0;
            for (const auto& p : resampled) {
                const double d = std::hypot(p.x - kasaCx, p.y - kasaCy) - kasaR;
                sumSq += d * d;
            }
            circleRmsErr = static_cast<float>(std::sqrt(sumSq / static_cast<double>(resampled.size()))) / kasaR;
        }
    }

    // --- PCA Rotated Ellipse Fit ---
    // Covariance matrix of resampled points gives orientation angle and semi-axes (ra, rb).
    const double invN = 1.0 / static_cast<double>(resampled.size());
    const double cxx = suu * invN;
    const double cxy = suv * invN;
    const double cyy = svv * invN;

    const double trace = cxx + cyy;
    const double diff  = cxx - cyy;
    const double disc  = std::hypot(diff, 2.0 * cxy);
    const double lambda1 = 0.5 * (trace + disc);
    const double lambda2 = std::max(1e-9, 0.5 * (trace - disc));

    // For a uniform ellipse boundary, Var = 0.5 * r^2, so r = sqrt(2 * lambda)
    const float pcaRa = static_cast<float>(std::sqrt(2.0 * lambda1));
    const float pcaRb = static_cast<float>(std::sqrt(2.0 * lambda2));
    const float pcaAngle = 0.5f * static_cast<float>(std::atan2(2.0 * cxy, diff));

    float ellipseRmsErr = 1e9f;
    if (pcaRa > 1e-3f && pcaRb > 1e-3f) {
        const float cosA = std::cos(-pcaAngle);
        const float sinA = std::sin(-pcaAngle);
        double sumSq = 0.0;
        for (const auto& p : resampled) {
            const float dx = static_cast<float>(p.x - meanX);
            const float dy = static_cast<float>(p.y - meanY);
            const float lx = dx * cosA - dy * sinA;
            const float ly = dx * sinA + dy * cosA;
            const float normDist = std::hypot(lx / pcaRa, ly / pcaRb);
            const double err = static_cast<double>(normDist - 1.0f);
            sumSq += err * err;
        }
        ellipseRmsErr = static_cast<float>(std::sqrt(sumSq * invN));
    }

    // --- Score all candidates by normalized confidence [0, 1] ---
    // Each shape is judged against its own dedicated tuner ratio.
    // The highest-confidence shape wins, provided it leads the runner-up by at least winnerMarginRatio.
    struct Candidate {
        RecognizedShapeType type = RecognizedShapeType::None;
        float confidence = -1.0f;
    };

    Candidate best;
    Candidate secondBest;

    auto SubmitCandidate = [&](RecognizedShapeType t, float err, float tol) {
        if (tol <= 1e-4f || err > tol) return;
        float conf = std::clamp(1.0f - (err / tol), 0.0f, 1.0f);
        if (conf > best.confidence) {
            secondBest = best;
            best = { t, conf };
        } else if (conf > secondBest.confidence) {
            secondBest = { t, conf };
        }
    };

    if (polyType != RecognizedShapeType::None) {
        float polyTol = 0.09f;
        switch (polyType) {
            case RecognizedShapeType::Triangle:      polyTol = snap.triangleFitToleranceRatio; break;
            case RecognizedShapeType::Square:        polyTol = snap.squareFitToleranceRatio; break;
            case RecognizedShapeType::Rectangle:     polyTol = snap.rectangleFitToleranceRatio; break;
            case RecognizedShapeType::Parallelogram:
            case RecognizedShapeType::Quadrilateral: polyTol = snap.quadFitToleranceRatio; break;
            default: break;
        }
        SubmitCandidate(polyType, polyRmsErr, polyTol);
    }

    const float aspectDiff = (pcaRa > 1e-4f) ? std::abs(pcaRa - pcaRb) / pcaRa : 1.0f;
    if (aspectDiff <= snap.circleAspectTolerance) {
        // Near-circular loop: promote to Circle only (don't let Ellipse compete against it)
        SubmitCandidate(RecognizedShapeType::Circle, circleRmsErr, snap.circleFitToleranceRatio);
    } else {
        SubmitCandidate(RecognizedShapeType::Ellipse, ellipseRmsErr, snap.ellipseFitToleranceRatio);
    }

    // Winner must beat the runner-up by at least winnerMarginRatio (e.g. 10%)
    if (best.type != RecognizedShapeType::None) {
        if (secondBest.type != RecognizedShapeType::None &&
            (best.confidence - secondBest.confidence) < snap.winnerMarginRatio) {
            return result; // Ambiguous tie: leave as freehand
        }

        result.type = best.type;
        result.confidence = best.confidence;

        // Helper: snap an angle (radians) to the nearest 45-degree multiple if within axisSnapAngleDeg
        auto SnapAngle = [&](float angleRad) -> float {
            if (snap.axisSnapAngleDeg <= 0.01f) return angleRad;
            constexpr float kPiOver4 = 0.78539816339744830962f;
            float snapped = std::round(angleRad / kPiOver4) * kPiOver4;
            float diffDeg = std::abs(angleRad - snapped) * (180.0f / 3.14159265358979323846f);
            return (diffDeg <= snap.axisSnapAngleDeg) ? snapped : angleRad;
        };

        if (best.type == RecognizedShapeType::Circle) {
            SampleEllipse(kasaCx, kasaCy, kasaR, kasaR, 0.0f, avgRadius, result.syntheticPoints);
        } else if (best.type == RecognizedShapeType::Ellipse) {
            SampleEllipse(static_cast<float>(meanX), static_cast<float>(meanY), pcaRa, pcaRb, SnapAngle(pcaAngle), avgRadius, result.syntheticPoints);
        } else if (best.type == RecognizedShapeType::Square || best.type == RecognizedShapeType::Rectangle) {
            // Generate a mathematically perfect Rectangle or Square aligned to the drawn orientation
            float angle = SnapAngle(static_cast<float>(std::atan2(
                polygonVertices[1].y - polygonVertices[0].y,
                polygonVertices[1].x - polygonVertices[0].x)));
            float edge0 = static_cast<float>(std::hypot(polygonVertices[1].x - polygonVertices[0].x,
                                                        polygonVertices[1].y - polygonVertices[0].y));
            float edge1 = static_cast<float>(std::hypot(polygonVertices[2].x - polygonVertices[1].x,
                                                        polygonVertices[2].y - polygonVertices[1].y));
            float edge2 = static_cast<float>(std::hypot(polygonVertices[3].x - polygonVertices[2].x,
                                                        polygonVertices[3].y - polygonVertices[2].y));
            float edge3 = static_cast<float>(std::hypot(polygonVertices[0].x - polygonVertices[3].x,
                                                        polygonVertices[0].y - polygonVertices[3].y));
            float w = 0.5f * (edge0 + edge2);
            float h = 0.5f * (edge1 + edge3);
            if (best.type == RecognizedShapeType::Square) {
                float side = 0.5f * (w + h);
                w = side;
                h = side;
            }
            float qcx = 0.25f * static_cast<float>(polygonVertices[0].x + polygonVertices[1].x + polygonVertices[2].x + polygonVertices[3].x);
            float qcy = 0.25f * static_cast<float>(polygonVertices[0].y + polygonVertices[1].y + polygonVertices[2].y + polygonVertices[3].y);
            float cosA = std::cos(angle), sinA = std::sin(angle);
            float hw = w * 0.5f, hh = h * 0.5f;
            std::vector<StrokePoint> perfectQuad;
            perfectQuad.reserve(4);
            const float sx[4] = { -hw,  hw,  hw, -hw };
            const float sy[4] = { -hh, -hh,  hh,  hh };
            for (int k = 0; k < 4; ++k) {
                perfectQuad.emplace_back(qcx + sx[k] * cosA - sy[k] * sinA,
                                         qcy + sx[k] * sinA + sy[k] * cosA,
                                         avgRadius);
            }
            SampleClosedPolygon(perfectQuad, avgRadius, result.syntheticPoints);
        } else if (best.type == RecognizedShapeType::Parallelogram) {
            // Average the opposite sides, which makes each pair exactly parallel and equal
            auto& v = polygonVertices;
            const double cx4 = 0.25 * (v[0].x + v[1].x + v[2].x + v[3].x), cy4 = 0.25 * (v[0].y + v[1].y + v[2].y + v[3].y);
            const double ux = 0.5 * ((v[1].x - v[0].x) + (v[2].x - v[3].x)), uy = 0.5 * ((v[1].y - v[0].y) + (v[2].y - v[3].y));
            const double wx = 0.5 * ((v[3].x - v[0].x) + (v[2].x - v[1].x)), wy = 0.5 * ((v[3].y - v[0].y) + (v[2].y - v[1].y));
            const double su[4] = { -0.5, 0.5, 0.5, -0.5 }, sw[4] = { -0.5, -0.5, 0.5, 0.5 };
            for (int k = 0; k < 4; ++k) {
                v[k].x = cx4 + su[k] * ux + sw[k] * wx;
                v[k].y = cy4 + su[k] * uy + sw[k] * wy;
            }
            SampleClosedPolygon(v, avgRadius, result.syntheticPoints);
        } else {
            if (best.type == RecognizedShapeType::Triangle && SnapRightTriangle(polygonVertices, snap)) {
                result.type = RecognizedShapeType::RightTriangle;
            }
            SampleClosedPolygon(polygonVertices, avgRadius, result.syntheticPoints);
        }
        return result;
    }

    return result;
}

void ShapeRecognizer::SampleClosedPolygon(
    const std::vector<StrokePoint>& vertices,
    float radius,
    std::vector<StrokePoint>& outPoints)
{
    if (vertices.size() < 3) return;
    outPoints.reserve(vertices.size() + 1);
    for (const auto& v : vertices) {
        outPoints.emplace_back(v.x, v.y, radius);
    }
    // Seamlessly close loop back to first vertex
    outPoints.emplace_back(vertices[0].x, vertices[0].y, radius);
}

void ShapeRecognizer::SampleEllipse(
    float cx, float cy, float rx, float ry,
    float angleRad,
    float radius,
    std::vector<StrokePoint>& outPoints)
{
    constexpr size_t kTotalSamples = 64;
    outPoints.reserve(kTotalSamples + 1);
    constexpr float kTwoPi = 6.28318530717958647692f;
    const float cosA = std::cos(angleRad);
    const float sinA = std::sin(angleRad);

    for (size_t i = 0; i <= kTotalSamples; ++i) {
        float theta = (static_cast<float>(i) / static_cast<float>(kTotalSamples)) * kTwoPi;
        float lx = rx * std::cos(theta);
        float ly = ry * std::sin(theta);
        float x = cx + lx * cosA - ly * sinA;
        float y = cy + lx * sinA + ly * cosA;
        outPoints.emplace_back(x, y, radius);
    }
}

} // namespace Folio
