// Fills a closed outline: with triangles for solid color and gradients, with lines for hatches,
// with dots for the dotted pattern. Also finds the loop that a hand-drawn stroke makes.
//
// Turning an outline into triangles is done by the libtess2 library, which copes with outlines that
// cross themselves.

#include "pipelines/fill/ink_fill.hpp"

#include <algorithm>
#include <cmath>
#include <memory>

#include <tesselator.h>

#include "core/damaged_points.hpp"
#include "core/segment_math.hpp"

namespace Folio {
namespace {

// Frees a libtess2 object when it goes out of scope, so none can leak
struct TessDeleter {
    void operator()(TESStesselator* t) const noexcept { tessDeleteTess(t); }
};
using TessPtr = std::unique_ptr<TESStesselator, TessDeleter>;

bool HolesUsable(FillHoles holes) {
    return std::all_of(holes.begin(), holes.end(),
                       [](const auto& hole) { return AllUsable(std::span<const Point2D>(hole)); });
}

// Runs libtess2 over an outline and its holes. Returns null when there is nothing to fill, or when a
// corner is damaged.
//
// Points are made relative to the first one, because libtess2 uses 32-bit floats and those lose
// precision far from the origin. With the NonZero rule a hole must run the other way round from the
// outline; FindFillRegion returns them like that.
TessPtr Tessellate(std::span<const Point2D> loop, FillRule rule, int elementType, FillHoles holes = {}) {
    // libtess2 crashes on corners that are not a number
    if (loop.size() < 3 || !AllUsable(loop) || !HolesUsable(holes)) return nullptr;
    TessPtr tess(tessNewTess(nullptr));
    if (!tess) return nullptr;
    std::vector<TESSreal> xy;
    const auto add = [&](std::span<const Point2D> contour) {
        xy.clear();
        for (const auto& p : contour) {
            xy.push_back(static_cast<TESSreal>(p.x - loop[0].x));
            xy.push_back(static_cast<TESSreal>(p.y - loop[0].y));
        }
        tessAddContour(tess.get(), 2, xy.data(), 2 * sizeof(TESSreal), static_cast<int>(contour.size()));
    };
    add(loop);
    for (const auto& hole : holes) {
        if (hole.size() >= 3) add(hole);
    }
    const int winding = rule == FillRule::EvenOdd ? TESS_WINDING_ODD : TESS_WINDING_NONZERO;
    const TESSreal up[3] = {0.0f, 0.0f, 1.0f}; // fixed, so boundary contours have a known direction
    if (!tessTesselate(tess.get(), winding, elementType, 3, 2, up)) return nullptr;
    return tess;
}

// Adds a thin strip along every border that fades to transparent, which hides the jagged edge of
// the triangles
void AppendFeather(std::span<const Point2D> loop, FillRule rule, uint32_t color, double widthMm, FillMesh& out,
                   FillHoles holes = {}) {
    const TessPtr tess = Tessellate(loop, rule, TESS_BOUNDARY_CONTOURS, holes);
    if (!tess) return;
    const TESSreal* v = tessGetVertices(tess.get());
    const TESSindex* contours = tessGetElements(tess.get());
    for (int c = 0; c < tessGetElementCount(tess.get()); ++c) {
        const int first = contours[2 * c], count = contours[2 * c + 1];
        // Fewer than three points enclose nothing
        if (count < 3) continue;
        const uint32_t base = static_cast<uint32_t>(out.vertices.size());
        // Each border point becomes two: one on the edge in full color, one just outside,
        // transparent
        for (int i = 0; i < count; ++i) {
            const TESSreal* prev = v + 2 * (first + (i + count - 1) % count);
            const TESSreal* cur = v + 2 * (first + i);
            const TESSreal* next = v + 2 * (first + (i + 1) % count);
            // The direction pointing out of the shape: to the right of travel, because libtess2
            // runs outer borders counter-clockwise and holes clockwise
            const auto normal = [](const TESSreal* a, const TESSreal* b) {
                const double dx = b[0] - a[0], dy = b[1] - a[1];
                const double len = std::max(1e-9, std::hypot(dx, dy));
                return Point2D{dy / len, -dx / len};
            };
            const Point2D n0 = normal(prev, cur), n1 = normal(cur, next);
            // At a corner the strip must reach farther to stay equally wide. This is limited so a
            // sharp corner does not grow a spike.
            const double scale = widthMm / std::max(0.5, 1.0 + n0.x * n1.x + n0.y * n1.y);
            const float x = static_cast<float>(cur[0] + loop[0].x), y = static_cast<float>(cur[1] + loop[0].y);
            out.vertices.push_back({x, y, color});
            out.vertices.push_back({x + static_cast<float>((n0.x + n1.x) * scale),
                                    y + static_cast<float>((n0.y + n1.y) * scale), 0u});
        }
        // Two triangles join each pair of points to the next
        for (int i = 0; i < count; ++i) {
            const uint32_t a = base + 2 * i, b = base + 2 * ((i + 1) % count);
            out.indices.insert(out.indices.end(), {a, a + 1, b, b, a + 1, b + 1});
        }
    }
}

// Blends two packed colors, t = 0 gives a and 1 gives b
uint32_t MixPremultiplied(uint32_t a, uint32_t b, double t) {
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const double x = (a >> shift) & 0xFF, y = (b >> shift) & 0xFF;
        out |= static_cast<uint32_t>(x + (y - x) * t + 0.5) << shift;
    }
    return out;
}

// Splits every triangle into n x n smaller ones. The GPU blends color evenly across a triangle, so
// a round gradient needs many small ones to look round.
void Subdivide(FillMesh& mesh, double maxEdgeMm) {
    double longest = 0.0;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        for (int e = 0; e < 3; ++e) {
            const FillVertex &a = mesh.vertices[mesh.indices[i + e]], &b = mesh.vertices[mesh.indices[i + (e + 1) % 3]];
            longest = std::max(longest, std::hypot(double(a.x) - b.x, double(a.y) - b.y));
        }
    }
    const int triangles = static_cast<int>(mesh.indices.size() / 3);
    // All triangles are split by the same number, so neighbours share their edge points and no
    // cracks show. Limited to about 40,000 triangles in total.
    const int n = std::clamp(static_cast<int>(std::ceil(longest / std::max(maxEdgeMm, 1e-3))), 1,
                             std::max(1, static_cast<int>(std::sqrt(40000.0 / std::max(1, triangles)))));
    if (n == 1) return;
    FillMesh out;
    for (int t = 0; t < triangles; ++t) {
        const FillVertex a = mesh.vertices[mesh.indices[3 * t]], b = mesh.vertices[mesh.indices[3 * t + 1]],
                         c = mesh.vertices[mesh.indices[3 * t + 2]];
        // Place points in rows across the triangle. Each is a mix of the corners a, b and c.
        const uint32_t base = static_cast<uint32_t>(out.vertices.size());
        for (int j = 0; j <= n; ++j) {
            for (int i = 0; i <= n - j; ++i) {
                const double wa = n - i - j, wb = i, wc = j;
                out.vertices.push_back({static_cast<float>((a.x * wa + b.x * wb + c.x * wc) / n),
                                        static_cast<float>((a.y * wa + b.y * wb + c.y * wc) / n), a.colorRgba});
            }
        }
        // Index of point i in row j. Rows get one point shorter each time.
        const auto at = [&](int i, int j) { return base + static_cast<uint32_t>(j * (n + 1) - j * (j - 1) / 2 + i); };
        for (int j = 0; j < n; ++j) {
            for (int i = 0; i < n - j; ++i) {
                out.indices.insert(out.indices.end(), {at(i, j), at(i + 1, j), at(i, j + 1)});
                if (i + j + 1 < n) out.indices.insert(out.indices.end(), {at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
            }
        }
    }
    mesh = std::move(out);
}

// Draws parallel lines at angleRad across the outline and calls span(start, end, row, place) for
// each stretch that is inside. start and end are distances along the line, and place(u) turns such
// a distance into a canvas point.
template <typename Span>
void ScanFill(std::span<const Point2D> loop, FillHoles holes, FillRule rule, double angleRad, double spacingMm,
              Span&& span) {
    const double c = std::cos(angleRad), s = std::sin(angleRad);
    // Turn the outline so the lines run flat, which makes finding the crossings simple
    std::vector<Point2D> r; // The turned outline: x along the lines, y across them
    double lo = 1e18, hi = -1e18;
    for (const auto& p : loop) {
        r.push_back({p.x * c + p.y * s, -p.x * s + p.y * c});
        lo = std::min(lo, r.back().y);
        hi = std::max(hi, r.back().y);
    }
    const double spacing = std::max(spacingMm, (hi - lo) / 2000.0); // bounds the work on huge shapes
    const double middle = 0.5 * (lo + hi);                          // centered, so it moves with the shape
    const int first = static_cast<int>(std::ceil((lo - middle) / spacing));
    const int last = static_cast<int>(std::floor((hi - middle) / spacing));
    // Turns a point back to where it was on the canvas
    const auto place = [&](double u, double v) { return Point2D{u * c - v * s, u * s + v * c}; };

    std::vector<std::pair<double, int>> hits;
    for (int row = first; row <= last; ++row) {
        const double v = middle + row * spacing;
        if (std::min(v - lo, hi - v) < 0.2 * spacing) continue; // a line along the edge would stick out
        // Collect where this line crosses the outline and the holes, and in which direction
        hits.clear();
        const auto cross = [&](Point2D a, Point2D b) {
            if ((a.y <= v) == (b.y <= v)) return;
            hits.emplace_back(a.x + (v - a.y) / (b.y - a.y) * (b.x - a.x), b.y > a.y ? 1 : -1);
        };
        for (size_t i = 0; i < r.size(); ++i) cross(r[i], r[(i + 1) % r.size()]);
        const auto turned = [&](Point2D p) { return Point2D{p.x * c + p.y * s, -p.x * s + p.y * c}; };
        for (const auto& hole : holes) {
            for (size_t i = 0; i < hole.size(); ++i) cross(turned(hole[i]), turned(hole[(i + 1) % hole.size()]));
        }
        std::sort(hits.begin(), hits.end());
        // Go along the line from crossing to crossing. The fill rule says whether the stretch after
        // each one is inside.
        int winding = 0, crossings = 0;
        double start = 0.0;
        bool inside = false;
        for (const auto& [u, direction] : hits) {
            winding += direction;
            ++crossings;
            const bool now = rule == FillRule::EvenOdd ? (crossings & 1) != 0 : winding != 0;
            if (now == inside) continue;
            if (now) start = u;
            else span(start, u, row, [&](double at) { return place(at, v); });
            inside = now;
        }
    }
}

// Whether the lines p1-p2 and p3-p4 cross. If they do, `at` is the spot.
bool SegmentsCross(Point2D p1, Point2D p2, Point2D p3, Point2D p4, Point2D& at) {
    const double dx = p2.x - p1.x, dy = p2.y - p1.y, ex = p4.x - p3.x, ey = p4.y - p3.y;
    const double denom = dx * ey - dy * ex;
    if (std::abs(denom) < 1e-12) return false; // Parallel
    const double t = ((p3.x - p1.x) * ey - (p3.y - p1.y) * ex) / denom;
    const double u = ((p3.x - p1.x) * dy - (p3.y - p1.y) * dx) / denom;
    if (t < 0.0 || t > 1.0 || u < 0.0 || u > 1.0) return false;
    at = {p1.x + t * dx, p1.y + t * dy};
    return true;
}

// Distance from p to the line a-b. `nearest` is the closest spot on the line.
double DistanceToSegment(Point2D p, Point2D a, Point2D b, Point2D& nearest) {
    const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    const double t = NearestOnSegment(p.x - a.x, p.y - a.y, dx, dy, len2);
    nearest = {a.x + t * dx, a.y + t * dy};
    return std::hypot(p.x - nearest.x, p.y - nearest.y);
}

} // namespace

// Appends to `out`, so several outlines can share one mesh
bool TessellateFill(std::span<const Point2D> loop, FillRule rule, uint32_t premulColorRgba, FillMesh& out,
                    double featherMm, FillHoles holes) {
    const TessPtr tess = Tessellate(loop, rule, TESS_POLYGONS, holes);
    if (!tess || tessGetElementCount(tess.get()) == 0) return false;

    const uint32_t base = static_cast<uint32_t>(out.vertices.size());
    const TESSreal* v = tessGetVertices(tess.get());
    for (int i = 0; i < tessGetVertexCount(tess.get()); ++i) {
        out.vertices.push_back({static_cast<float>(v[2 * i] + loop[0].x), static_cast<float>(v[2 * i + 1] + loop[0].y),
                                premulColorRgba});
    }
    const TESSindex* e = tessGetElements(tess.get());
    for (int i = 0; i < 3 * tessGetElementCount(tess.get()); ++i) out.indices.push_back(base + static_cast<uint32_t>(e[i]));

    if (featherMm > 0.0) AppendFeather(loop, rule, premulColorRgba, featherMm, out, holes);
    return true;
}

GradientLine GetGradientLine(std::span<const Point2D> loop, const InfillStyle& style) {
    if (loop.empty()) return {};
    if (style.type == InfillType::RadialGradient) {
        // From the middle of the box around the outline to its farthest corner
        Point2D lo = loop[0], hi = loop[0];
        for (const auto& p : loop) {
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
        }
        const Point2D middle{0.5 * (lo.x + hi.x), 0.5 * (lo.y + hi.y)};
        double radius = 1e-6;
        for (const auto& p : loop) radius = std::max(radius, std::hypot(p.x - middle.x, p.y - middle.y));
        return {middle, {middle.x + radius, middle.y}};
    }
    // As far as the outline reaches in the direction of the gradient
    const double angle = style.angleDeg * 3.14159265358979323846 / 180.0;
    const double dx = std::cos(angle), dy = std::sin(angle);
    double from = 1e18, to = -1e18;
    for (const auto& p : loop) {
        from = std::min(from, p.x * dx + p.y * dy);
        to = std::max(to, p.x * dx + p.y * dy);
    }
    return {{from * dx, from * dy}, {to * dx, to * dy}};
}

// Chooses the way to draw each infill type. A new infill type is added here.
bool BuildFill(std::span<const Point2D> loop, const InfillStyle& style, FillGeometry& out, double featherMm,
               FillHoles holes) {
    out.Clear();
    if (style.type == InfillType::None || loop.size() < 3) return false;

    // Skip damaged corners and fill what is left. Rare, so whole outlines are not copied.
    if (!AllUsable(loop) || !HolesUsable(holes)) {
        const std::vector<Point2D> goodLoop = KeepUsable(loop);
        std::vector<std::vector<Point2D>> goodHoles;
        for (const auto& hole : holes) goodHoles.push_back(KeepUsable(std::span<const Point2D>(hole)));
        return BuildFill(goodLoop, style, out, featherMm, goodHoles);
    }

    const FillRule rule = style.evenOdd ? FillRule::EvenOdd : FillRule::NonZero;
    const uint32_t color = PackPremultipliedGpuColor(style.color);
    const double angle = style.angleDeg * 3.14159265358979323846 / 180.0;

    if (style.type == InfillType::Solid) return TessellateFill(loop, rule, color, out.mesh, featherMm, holes);

    if (style.type == InfillType::LinearGradient || style.type == InfillType::RadialGradient) {
        constexpr uint32_t kInk = 0xFFFFFFFFu; // placeholder; the feather's outer vertices stay 0
        if (!TessellateFill(loop, rule, kInk, out.mesh, 0.0, holes)) return false;
        const bool radial = style.type == InfillType::RadialGradient;
        const auto [start, end] = GetGradientLine(loop, style);
        const double dx = end.x - start.x, dy = end.y - start.y;
        const double length = std::max(1e-9, std::hypot(dx, dy));
        if (radial) Subdivide(out.mesh, length / 10.0);
        if (featherMm > 0.0) AppendFeather(loop, rule, kInk, featherMm, out.mesh, holes);
        const uint32_t color2 = PackPremultipliedGpuColor(style.color2);
        // Color every point by where it lies between the start and end color
        for (auto& v : out.mesh.vertices) {
            if (v.colorRgba == 0u) continue; // The transparent side of the feather
            const double x = v.x - start.x, y = v.y - start.y;
            const double t = radial ? std::hypot(x, y) / length : (x * dx + y * dy) / (length * length);
            v.colorRgba = MixPremultiplied(color, color2, std::clamp(t, 0.0, 1.0));
        }
        return true;
    }

    // Hatches and dots. Sizes left at 0 are chosen from the outline width.
    const double width = style.lineWidthMm > 0.0 ? style.lineWidthMm : std::max(0.25, style.outlineWidthMm * 0.35);
    const double spacing = style.spacingMm > 0.0 ? style.spacingMm : std::max(2.5, width * 6.0);
    const float radius = static_cast<float>(0.5 * width);
    // Lines are drawn opaque and made see-through as one layer (lineOpacity), so crossings do not
    // get darker
    ColorRgba opaque = style.color;
    out.lineOpacity = static_cast<float>(opaque.a) / 255.0f;
    opaque.a = 255;
    const uint32_t ink = PackPremultipliedGpuColor(opaque);
    // Adds one line with round ends. A line of no length is a dot.
    const auto emit = [&](Point2D a, Point2D b, float r) {
        out.lines.push_back(CapsuleInstance{CapsuleVec2(static_cast<float>(a.x), static_cast<float>(a.y)),
                                            CapsuleVec2(static_cast<float>(b.x), static_cast<float>(b.y)),
                                            CapsuleVec2(r, r), ink, ink});
    };

    if (style.type == InfillType::HatchDots) {
        const float dot = static_cast<float>(width);
        // At most about 1000 dots in each direction. A huge shape gets them farther apart instead of
        // millions of them.
        double reach = 0.0;
        for (const auto& p : loop) reach = std::max(reach, std::hypot(p.x - loop[0].x, p.y - loop[0].y));
        const double step = std::max(spacing, reach / 1000.0);
        ScanFill(loop, holes, rule, angle, step, [&](double u0, double u1, int row, const auto& place) {
            // Every other row is moved half a step, so the dots do not form columns
            const double shift = (row & 1) ? 0.5 * step : 0.0;
            for (double u = std::ceil((u0 + dot - shift) / step) * step + shift; u <= u1 - dot; u += step) {
                emit(place(u), place(u), dot);
            }
        });
    } else {
        const auto lines = [&](double degrees) {
            const double a = degrees * 3.14159265358979323846 / 180.0 + angle;
            // The ends are pulled in by the radius, so the round caps do not stick out
            ScanFill(loop, holes, rule, a, spacing, [&](double u0, double u1, int, const auto& place) {
                if (u1 - u0 > 2.0 * radius) emit(place(u0 + radius), place(u1 - radius), radius);
            });
        };
        if (style.type == InfillType::HatchHorizontal) lines(0.0);
        if (style.type == InfillType::HatchVertical) lines(90.0);
        if (style.type == InfillType::HatchDiagonal || style.type == InfillType::HatchCross) lines(-45.0);
        if (style.type == InfillType::HatchCross) lines(45.0);
    }
    return !out.lines.empty();
}

// Adds up the areas of the triangles, which gives the right answer for self-crossing outlines too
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

// Counts how often a line going right from the point crosses the outline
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

// Tries the three ways a stroke can close, in order: the ends meet, the stroke crosses itself, or
// one end stops just short of another part. The longest loop found wins.
bool FindFillLoop(std::span<const StrokePoint> stroke, double gapMm, std::vector<Point2D>& outLoop, double minAreaMm2) {
    std::vector<Point2D> p;
    std::vector<double> along; // arc length up to each point
    // Copy the stroke without repeated points
    for (const auto& s : stroke) {
        if (!p.empty() && std::hypot(s.x - p.back().x, s.y - p.back().y) < 1e-4) continue;
        along.push_back(p.empty() ? 0.0 : along.back() + std::hypot(s.x - p.back().x, s.y - p.back().y));
        p.push_back({s.x, s.y});
    }
    if (p.size() < 3) return false;

    std::vector<Point2D> best;
    double bestLength = 0.0;
    // Keeps the loop when it is the longest so far and not too small
    const auto consider = [&](std::vector<Point2D> loop, double length) {
        if (length <= bestLength || FillArea(loop) < minAreaMm2) return;
        best = std::move(loop);
        bestLength = length;
    };

    // 1. The ends meet, so the whole stroke is the loop
    if (std::hypot(p.back().x - p.front().x, p.back().y - p.front().y) <= gapMm) {
        consider(p, along.back());
    } else {
        // 2. It crosses itself: keep what lies between the two passes. i is the earlier piece and j
        //    the later one, searched from the end so the longest loop is found first.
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
        // 3. One end stops just short of another part of the stroke, like the tail of a "6"
        for (const bool fromEnd : {false, true}) {
            const Point2D tip = fromEnd ? p.back() : p.front();
            for (size_t i = 0; i + 1 < p.size(); ++i) {
                const size_t k = fromEnd ? i : p.size() - 2 - i; // Farthest along the stroke first
                // How far along the stroke the two spots are. Close together, they are just the end
                // of the stroke itself and not a loop.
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
