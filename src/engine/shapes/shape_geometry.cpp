#include "core/shape_geometry.hpp"

#include <algorithm>
#include <cmath>

namespace Folio {
namespace {

constexpr double kPi = 3.14159265358979323846;

/// Stretches points so their bounding box becomes the unit box
void FitUnitBox(std::vector<Point2D>& points) {
    Point2D lo{1e18, 1e18}, hi{-1e18, -1e18};
    for (const auto& p : points) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
    }
    const double w = std::max(1e-9, hi.x - lo.x), h = std::max(1e-9, hi.y - lo.y);
    for (auto& p : points) p = {(p.x - lo.x) / w - 0.5, (p.y - lo.y) / h - 0.5};
}

std::vector<Point2D> StandardUnitPoints(const ShapeDefinition& s) {
    std::vector<Point2D> v;
    const int sides = std::clamp(s.sides, 3, 64);
    const auto polar = [](double radius, double turns) {
        const double a = 2.0 * kPi * turns - kPi / 2.0; // first corner points up
        return Point2D{radius * std::cos(a), radius * std::sin(a)};
    };
    switch (s.kind) {
        case ShapeKind::Rectangle:
        case ShapeKind::Quadrilateral:
            return {{-0.5, -0.5}, {0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}};
        case ShapeKind::Triangle:
            return {{0.0, -0.5}, {0.5, 0.5}, {-0.5, 0.5}};
        case ShapeKind::RightTriangle:
            return {{-0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}};
        case ShapeKind::Parallelogram:
            return {{-0.25, -0.5}, {0.5, -0.5}, {0.25, 0.5}, {-0.5, 0.5}};
        case ShapeKind::RegularPolygon:
            for (int i = 0; i < sides; ++i) v.push_back(polar(1.0, static_cast<double>(i) / sides));
            break;
        case ShapeKind::Star:
            for (int i = 0; i < 2 * sides; ++i) {
                v.push_back(polar(i % 2 == 0 ? 1.0 : std::clamp(s.innerRatio, 0.05, 1.0), 0.5 * i / sides));
            }
            break;
        case ShapeKind::Heart:
            for (int i = 0; i < 64; ++i) {
                const double t = 2.0 * kPi * i / 64.0, a = std::sin(t);
                v.push_back({16.0 * a * a * a,
                             -(13.0 * std::cos(t) - 5.0 * std::cos(2 * t) - 2.0 * std::cos(3 * t) - std::cos(4 * t))});
            }
            break;
        default:
            return v;
    }
    FitUnitBox(v);
    return v;
}

/// Segments needed for a circle arc of `sweep` radians to stay within tolerance
int ArcSegments(double radius, double sweep, double toleranceMm) {
    const double step = 2.0 * std::acos(std::clamp(1.0 - toleranceMm / std::max(radius, 1e-6), -1.0, 1.0));
    return static_cast<int>(std::clamp(std::ceil(sweep / std::max(step, 1e-3)), 2.0, 180.0));
}

} // namespace

std::vector<Point2D> BuildOutline(const ShapeDefinition& s, double toleranceMm) {
    std::vector<Point2D> local;
    const double hw = 0.5 * s.width, hh = 0.5 * s.height;
    toleranceMm = std::max(toleranceMm, 1e-3);

    if (!s.unitPoints.empty()) {
        for (const auto& p : s.unitPoints) local.push_back({p.x * s.width, p.y * s.height});
    } else if (s.kind == ShapeKind::Line) {
        local = {{-hw, 0.0}, {hw, 0.0}};
    } else if (s.kind == ShapeKind::Ellipse) {
        const int n = std::max(16, ArcSegments(std::max(std::abs(hw), std::abs(hh)), 2.0 * kPi, toleranceMm));
        for (int i = 0; i < n; ++i) {
            const double a = 2.0 * kPi * i / n;
            local.push_back({hw * std::cos(a), hh * std::sin(a)});
        }
    } else if (s.kind == ShapeKind::RoundedRectangle) {
        const double r = std::clamp(s.cornerRadiusMm, 0.0, std::min(std::abs(hw), std::abs(hh)));
        const int n = ArcSegments(r, kPi / 2.0, toleranceMm);
        const Point2D corners[4] = {{hw - r, -hh + r}, {hw - r, hh - r}, {-hw + r, hh - r}, {-hw + r, -hh + r}};
        for (int c = 0; c < 4; ++c) {
            for (int i = 0; i <= n; ++i) {
                const double a = kPi / 2.0 * (c - 1 + static_cast<double>(i) / n);
                local.push_back({corners[c].x + r * std::cos(a), corners[c].y + r * std::sin(a)});
            }
        }
    } else {
        for (const auto& p : StandardUnitPoints(s)) local.push_back({p.x * s.width, p.y * s.height});
    }

    const double cs = std::cos(s.rotationRad), sn = std::sin(s.rotationRad);
    for (auto& p : local) p = {s.center.x + p.x * cs - p.y * sn, s.center.y + p.x * sn + p.y * cs};
    return local;
}

std::vector<StrokePoint> BuildShapeStroke(const ShapeDefinition& shape, float radiusMm, double toleranceMm) {
    const std::vector<Point2D> outline = BuildOutline(shape, toleranceMm);
    std::vector<StrokePoint> points;
    points.reserve(outline.size() + 1);
    for (const auto& p : outline) points.emplace_back(p.x, p.y, radiusMm);
    if (shape.IsClosed() && !points.empty()) points.push_back(points.front());
    return points;
}

ShapeDefinition ShapeFromPolygon(ShapeKind kind, const std::vector<Point2D>& vertices, double rotationRad) {
    ShapeDefinition s;
    if (vertices.empty()) return s;
    s.kind = kind;
    s.rotationRad = rotationRad;

    const double cs = std::cos(rotationRad), sn = std::sin(rotationRad);
    Point2D lo{1e18, 1e18}, hi{-1e18, -1e18};
    for (const auto& p : vertices) {
        s.unitPoints.push_back({p.x * cs + p.y * sn, -p.x * sn + p.y * cs}); // into the shape's frame
        const Point2D& q = s.unitPoints.back();
        lo = {std::min(lo.x, q.x), std::min(lo.y, q.y)};
        hi = {std::max(hi.x, q.x), std::max(hi.y, q.y)};
    }
    s.width = std::max(1e-6, hi.x - lo.x);
    s.height = std::max(1e-6, hi.y - lo.y);
    const Point2D mid{0.5 * (lo.x + hi.x), 0.5 * (lo.y + hi.y)};
    s.center = {mid.x * cs - mid.y * sn, mid.x * sn + mid.y * cs};
    for (auto& p : s.unitPoints) p = {(p.x - mid.x) / s.width, (p.y - mid.y) / s.height};
    return s;
}

std::vector<std::vector<Point2D>> BuildHoles(const ShapeDefinition& s) {
    const double cs = std::cos(s.rotationRad), sn = std::sin(s.rotationRad);
    std::vector<std::vector<Point2D>> holes;
    for (const auto& unit : s.unitHoles) {
        auto& hole = holes.emplace_back();
        for (const auto& p : unit) {
            const double x = p.x * s.width, y = p.y * s.height;
            hole.push_back({s.center.x + x * cs - y * sn, s.center.y + x * sn + y * cs});
        }
    }
    return holes;
}

ShapeDefinition ShapeFromLine(Point2D a, Point2D b) {
    ShapeDefinition s;
    s.kind = ShapeKind::Line;
    s.center = {0.5 * (a.x + b.x), 0.5 * (a.y + b.y)};
    s.width = std::hypot(b.x - a.x, b.y - a.y);
    s.rotationRad = std::atan2(b.y - a.y, b.x - a.x);
    return s;
}

void ShapeBounds(const ShapeDefinition& shape, Point2D& outMin, Point2D& outMax) {
    outMin = outMax = shape.center;
    for (const auto& p : BuildOutline(shape)) {
        outMin = {std::min(outMin.x, p.x), std::min(outMin.y, p.y)};
        outMax = {std::max(outMax.x, p.x), std::max(outMax.y, p.y)};
    }
}

} // namespace Folio
