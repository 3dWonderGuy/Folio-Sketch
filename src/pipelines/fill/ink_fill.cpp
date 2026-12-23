#include "pipelines/fill/ink_fill.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

#include <tesselator.h>

namespace Folio {
namespace {

struct TessDeleter {
    void operator()(TESStesselator* t) const noexcept { tessDeleteTess(t); }
};
using TessPtr = std::unique_ptr<TESStesselator, TessDeleter>;

/// Runs libtess2 over one contour. Coordinates are made relative to the first point, because
/// libtess2 works in float and canvas coordinates can be large.
TessPtr Tessellate(std::span<const Point2D> loop, FillRule rule, int elementType) {
    if (loop.size() < 3) return nullptr;
    std::vector<TESSreal> xy;
    xy.reserve(loop.size() * 2);
    for (const auto& p : loop) {
        xy.push_back(static_cast<TESSreal>(p.x - loop[0].x));
        xy.push_back(static_cast<TESSreal>(p.y - loop[0].y));
    }
    TessPtr tess(tessNewTess(nullptr));
    if (!tess) return nullptr;
    tessAddContour(tess.get(), 2, xy.data(), 2 * sizeof(TESSreal), static_cast<int>(loop.size()));
    const int winding = rule == FillRule::EvenOdd ? TESS_WINDING_ODD : TESS_WINDING_NONZERO;
    const TESSreal up[3] = {0.0f, 0.0f, 1.0f}; // fixed, so boundary contours have a known direction
    if (!tessTesselate(tess.get(), winding, elementType, 3, 2, up)) return nullptr;
    return tess;
}

/// A strip along each boundary, fading to transparent outwards
void AppendFeather(std::span<const Point2D> loop, FillRule rule, uint32_t color, double widthMm, FillMesh& out) {
    const TessPtr tess = Tessellate(loop, rule, TESS_BOUNDARY_CONTOURS);
    if (!tess) return;
    const TESSreal* v = tessGetVertices(tess.get());
    const TESSindex* contours = tessGetElements(tess.get());
    for (int c = 0; c < tessGetElementCount(tess.get()); ++c) {
        const int first = contours[2 * c], count = contours[2 * c + 1];
        if (count < 3) continue;
        const uint32_t base = static_cast<uint32_t>(out.vertices.size());
        for (int i = 0; i < count; ++i) {
            const TESSreal* prev = v + 2 * (first + (i + count - 1) % count);
            const TESSreal* cur = v + 2 * (first + i);
            const TESSreal* next = v + 2 * (first + (i + 1) % count);
            // Outward is to the right of travel: outer contours run counter-clockwise, holes clockwise
            const auto normal = [](const TESSreal* a, const TESSreal* b) {
                const double dx = b[0] - a[0], dy = b[1] - a[1];
                const double len = std::max(1e-9, std::hypot(dx, dy));
                return Point2D{dy / len, -dx / len};
            };
            const Point2D n0 = normal(prev, cur), n1 = normal(cur, next);
            // Miter, limited so a sharp corner does not spike
            const double scale = widthMm / std::max(0.5, 1.0 + n0.x * n1.x + n0.y * n1.y);
            const float x = static_cast<float>(cur[0] + loop[0].x), y = static_cast<float>(cur[1] + loop[0].y);
            out.vertices.push_back({x, y, color});
            out.vertices.push_back({x + static_cast<float>((n0.x + n1.x) * scale),
                                    y + static_cast<float>((n0.y + n1.y) * scale), 0u});
        }
        for (int i = 0; i < count; ++i) {
            const uint32_t a = base + 2 * i, b = base + 2 * ((i + 1) % count);
            out.indices.insert(out.indices.end(), {a, a + 1, b, b, a + 1, b + 1});
        }
    }
}

/// Where segments p1-p2 and p3-p4 cross
bool SegmentsCross(Point2D p1, Point2D p2, Point2D p3, Point2D p4, Point2D& at) {
    const double dx = p2.x - p1.x, dy = p2.y - p1.y, ex = p4.x - p3.x, ey = p4.y - p3.y;
    const double denom = dx * ey - dy * ex;
    if (std::abs(denom) < 1e-12) return false;
    const double t = ((p3.x - p1.x) * ey - (p3.y - p1.y) * ex) / denom;
    const double u = ((p3.x - p1.x) * dy - (p3.y - p1.y) * dx) / denom;
    if (t < 0.0 || t > 1.0 || u < 0.0 || u > 1.0) return false;
    at = {p1.x + t * dx, p1.y + t * dy};
    return true;
}

double DistanceToSegment(Point2D p, Point2D a, Point2D b, Point2D& nearest) {
    const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    const double t = len2 > 1e-12 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / len2, 0.0, 1.0) : 0.0;
    nearest = {a.x + t * dx, a.y + t * dy};
    return std::hypot(p.x - nearest.x, p.y - nearest.y);
}

} // namespace

bool TessellateFill(std::span<const Point2D> loop, FillRule rule, uint32_t premulColorRgba, FillMesh& out,
                    double featherMm) {
    const TessPtr tess = Tessellate(loop, rule, TESS_POLYGONS);
    if (!tess || tessGetElementCount(tess.get()) == 0) return false;

    const uint32_t base = static_cast<uint32_t>(out.vertices.size());
    const TESSreal* v = tessGetVertices(tess.get());
    for (int i = 0; i < tessGetVertexCount(tess.get()); ++i) {
        out.vertices.push_back({static_cast<float>(v[2 * i] + loop[0].x), static_cast<float>(v[2 * i + 1] + loop[0].y),
                                premulColorRgba});
    }
    const TESSindex* e = tessGetElements(tess.get());
    for (int i = 0; i < 3 * tessGetElementCount(tess.get()); ++i) out.indices.push_back(base + static_cast<uint32_t>(e[i]));

    if (featherMm > 0.0) AppendFeather(loop, rule, premulColorRgba, featherMm, out);
    return true;
}

double FillArea(std::span<const Point2D> loop, FillRule rule) {
    FillMesh mesh;
    if (!TessellateFill(loop, rule, 0u, mesh)) return 0.0;
    double area = 0.0;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        const FillVertex &a = mesh.vertices[mesh.indices[i]], &b = mesh.vertices[mesh.indices[i + 1]],
                         &c = mesh.vertices[mesh.indices[i + 2]];
        area += 0.5 * std::abs(static_cast<double>(b.x - a.x) * (c.y - a.y) - static_cast<double>(b.y - a.y) * (c.x - a.x));
    }
    return area;
}

bool PointInFill(std::span<const Point2D> loop, Point2D point, FillRule rule) {
    int winding = 0, crossings = 0;
    for (size_t i = 0; i < loop.size(); ++i) {
        const Point2D a = loop[i], b = loop[(i + 1) % loop.size()];
        if ((a.y <= point.y) == (b.y <= point.y)) continue;
        if (a.x + (point.y - a.y) / (b.y - a.y) * (b.x - a.x) <= point.x) continue;
        winding += b.y > a.y ? 1 : -1;
        ++crossings;
    }
    return rule == FillRule::EvenOdd ? (crossings & 1) != 0 : winding != 0;
}

bool FindFillLoop(std::span<const StrokePoint> stroke, double gapMm, std::vector<Point2D>& outLoop, double minAreaMm2) {
    std::vector<Point2D> p;
    std::vector<double> along; // arc length up to each point
    for (const auto& s : stroke) {
        if (!p.empty() && std::hypot(s.x - p.back().x, s.y - p.back().y) < 1e-4) continue;
        along.push_back(p.empty() ? 0.0 : along.back() + std::hypot(s.x - p.back().x, s.y - p.back().y));
        p.push_back({s.x, s.y});
    }
    if (p.size() < 3) return false;

    std::vector<Point2D> best;
    double bestLength = 0.0;
    const auto consider = [&](std::vector<Point2D> loop, double length) {
        if (length <= bestLength || FillArea(loop) < minAreaMm2) return;
        best = std::move(loop);
        bestLength = length;
    };

    // The ends meet
    if (std::hypot(p.back().x - p.front().x, p.back().y - p.front().y) <= gapMm) {
        consider(p, along.back());
    } else {
        // It crosses itself: keep what lies between the two passes, preferring the longest
        size_t bi = 0, bj = 0;
        Point2D at, bestAt;
        double span = 0.0;
        for (size_t i = 0; i + 1 < p.size(); ++i) {
            for (size_t j = p.size() - 2; j > i + 1 && along[j] - along[i] > span; --j) {
                if (SegmentsCross(p[i], p[i + 1], p[j], p[j + 1], at)) {
                    span = along[j] - along[i];
                    bi = i;
                    bj = j;
                    bestAt = at;
                    break;
                }
            }
        }
        if (span > 0.0) {
            std::vector<Point2D> loop{bestAt};
            loop.insert(loop.end(), p.begin() + bi + 1, p.begin() + bj + 1);
            consider(std::move(loop), span);
        }
        // An end stops just short of another part of the stroke (like the tail of a "6")
        for (const bool fromEnd : {false, true}) {
            const Point2D tip = fromEnd ? p.back() : p.front();
            for (size_t i = 0; i + 1 < p.size(); ++i) {
                const size_t k = fromEnd ? i : p.size() - 2 - i; // farthest along the stroke first
                const double away = fromEnd ? along.back() - along[k + 1] : along[k];
                Point2D nearest;
                if (away < 4.0 * gapMm || DistanceToSegment(tip, p[k], p[k + 1], nearest) > gapMm) continue;
                std::vector<Point2D> loop{nearest};
                if (fromEnd) loop.insert(loop.end(), p.begin() + k + 1, p.end());
                else loop.insert(loop.end(), p.begin(), p.begin() + k + 1);
                consider(std::move(loop), away);
                break;
            }
        }
    }

    if (best.empty()) return false;
    outLoop = std::move(best);
    return true;
}

} // namespace Folio
