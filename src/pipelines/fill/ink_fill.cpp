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

/// Runs libtess2 over a boundary and its holes. Coordinates are made relative to the first point,
/// because libtess2 works in float and canvas coordinates can be large. Holes must wind against the
/// loop for the non-zero rule, which is how FindFillRegion returns them.
TessPtr Tessellate(std::span<const Point2D> loop, FillRule rule, int elementType, FillHoles holes = {}) {
    if (loop.size() < 3) return nullptr;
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

/// A strip along each boundary, fading to transparent outwards
void AppendFeather(std::span<const Point2D> loop, FillRule rule, uint32_t color, double widthMm, FillMesh& out,
                   FillHoles holes = {}) {
    const TessPtr tess = Tessellate(loop, rule, TESS_BOUNDARY_CONTOURS, holes);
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

uint32_t MixPremultiplied(uint32_t a, uint32_t b, double t) {
    uint32_t out = 0;
    for (int shift = 0; shift < 32; shift += 8) {
        const double x = (a >> shift) & 0xFF, y = (b >> shift) & 0xFF;
        out |= static_cast<uint32_t>(x + (y - x) * t + 0.5) << shift;
    }
    return out;
}

/// Splits every triangle into n*n, so that a curved colour ramp has vertices to follow
void Subdivide(FillMesh& mesh, double maxEdgeMm) {
    double longest = 0.0;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        for (int e = 0; e < 3; ++e) {
            const FillVertex &a = mesh.vertices[mesh.indices[i + e]], &b = mesh.vertices[mesh.indices[i + (e + 1) % 3]];
            longest = std::max(longest, std::hypot(double(a.x) - b.x, double(a.y) - b.y));
        }
    }
    const int triangles = static_cast<int>(mesh.indices.size() / 3);
    // One count for all triangles, so neighbours share the same edge points and leave no cracks
    const int n = std::clamp(static_cast<int>(std::ceil(longest / std::max(maxEdgeMm, 1e-3))), 1,
                             std::max(1, static_cast<int>(std::sqrt(40000.0 / std::max(1, triangles)))));
    if (n == 1) return;
    FillMesh out;
    for (int t = 0; t < triangles; ++t) {
        const FillVertex a = mesh.vertices[mesh.indices[3 * t]], b = mesh.vertices[mesh.indices[3 * t + 1]],
                         c = mesh.vertices[mesh.indices[3 * t + 2]];
        const uint32_t base = static_cast<uint32_t>(out.vertices.size());
        for (int j = 0; j <= n; ++j) {
            for (int i = 0; i <= n - j; ++i) {
                const double wa = n - i - j, wb = i, wc = j;
                out.vertices.push_back({static_cast<float>((a.x * wa + b.x * wb + c.x * wc) / n),
                                        static_cast<float>((a.y * wa + b.y * wb + c.y * wc) / n), a.colorRgba});
            }
        }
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

/// Calls span(u0, u1, row, place) for every stretch inside the loop, along parallel lines at angleRad
template <typename Span>
void ScanFill(std::span<const Point2D> loop, FillHoles holes, FillRule rule, double angleRad, double spacingMm,
              Span&& span) {
    const double c = std::cos(angleRad), s = std::sin(angleRad);
    std::vector<Point2D> r; // x along the lines, y across them
    double lo = 1e18, hi = -1e18;
    for (const auto& p : loop) {
        r.push_back({p.x * c + p.y * s, -p.x * s + p.y * c});
        lo = std::min(lo, r.back().y);
        hi = std::max(hi, r.back().y);
    }
    const double spacing = std::max(spacingMm, (hi - lo) / 2000.0); // bounds the work on huge shapes
    const double middle = 0.5 * (lo + hi);                          // centred, so it moves with the shape
    const int first = static_cast<int>(std::ceil((lo - middle) / spacing));
    const int last = static_cast<int>(std::floor((hi - middle) / spacing));
    const auto place = [&](double u, double v) { return Point2D{u * c - v * s, u * s + v * c}; };

    std::vector<std::pair<double, int>> hits;
    for (int row = first; row <= last; ++row) {
        const double v = middle + row * spacing;
        if (std::min(v - lo, hi - v) < 0.2 * spacing) continue; // a line along the edge would stick out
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

void AppendFillFeather(std::span<const Point2D> loop, FillRule rule, uint32_t premulColorRgba, double widthMm,
                       FillMesh& out, FillHoles holes) {
    if (widthMm > 0.0) AppendFeather(loop, rule, premulColorRgba, widthMm, out, holes);
}

bool BuildFill(std::span<const Point2D> loop, const InfillStyle& style, FillGeometry& out, double featherMm,
               FillHoles holes) {
    out.Clear();
    if (style.type == InfillType::None || loop.size() < 3) return false;
    const FillRule rule = style.evenOdd ? FillRule::EvenOdd : FillRule::NonZero;
    const uint32_t color = PackPremultipliedGpuColor(style.color);
    const double angle = style.angleDeg * 3.14159265358979323846 / 180.0;

    if (style.type == InfillType::Solid) return TessellateFill(loop, rule, color, out.mesh, featherMm, holes);

    Point2D lo{1e18, 1e18}, hi{-1e18, -1e18};
    for (const auto& p : loop) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
    }

    if (style.type == InfillType::LinearGradient || style.type == InfillType::RadialGradient) {
        constexpr uint32_t kInk = 0xFFFFFFFFu; // placeholder; the feather's outer vertices stay 0
        if (!TessellateFill(loop, rule, kInk, out.mesh, 0.0, holes)) return false;
        const bool radial = style.type == InfillType::RadialGradient;
        const Point2D middle{0.5 * (lo.x + hi.x), 0.5 * (lo.y + hi.y)};
        const double dx = std::cos(angle), dy = std::sin(angle);
        double from = 1e18, to = -1e18, radius = 1e-6;
        for (const auto& p : loop) {
            from = std::min(from, p.x * dx + p.y * dy);
            to = std::max(to, p.x * dx + p.y * dy);
            radius = std::max(radius, std::hypot(p.x - middle.x, p.y - middle.y));
        }
        if (radial) Subdivide(out.mesh, radius / 10.0);
        if (featherMm > 0.0) AppendFeather(loop, rule, kInk, featherMm, out.mesh, holes);
        const uint32_t end = PackPremultipliedGpuColor(style.color2);
        for (auto& v : out.mesh.vertices) {
            if (v.colorRgba == 0u) continue;
            const double t = radial ? std::hypot(v.x - middle.x, v.y - middle.y) / radius
                                    : (v.x * dx + v.y * dy - from) / std::max(1e-9, to - from);
            v.colorRgba = MixPremultiplied(color, end, std::clamp(t, 0.0, 1.0));
        }
        return true;
    }

    // Hatches and dots
    const double width = style.lineWidthMm > 0.0 ? style.lineWidthMm : std::max(0.25, style.outlineWidthMm * 0.35);
    const double spacing = style.spacingMm > 0.0 ? style.spacingMm : std::max(2.5, width * 6.0);
    const float radius = static_cast<float>(0.5 * width);
    ColorRgba opaque = style.color;
    out.lineOpacity = static_cast<float>(opaque.a) / 255.0f;
    opaque.a = 255;
    const uint32_t ink = PackPremultipliedGpuColor(opaque);
    const auto emit = [&](Point2D a, Point2D b, float r) {
        out.lines.push_back(CapsuleInstance{CapsuleVec2(static_cast<float>(a.x), static_cast<float>(a.y)),
                                            CapsuleVec2(static_cast<float>(b.x), static_cast<float>(b.y)),
                                            CapsuleVec2(r, r), ink, ink});
    };

    if (style.type == InfillType::HatchDots) {
        const float dot = static_cast<float>(width);
        ScanFill(loop, holes, rule, angle, spacing, [&](double u0, double u1, int row, const auto& place) {
            const double shift = (row & 1) ? 0.5 * spacing : 0.0;
            for (double u = std::ceil((u0 + dot - shift) / spacing) * spacing + shift; u <= u1 - dot; u += spacing) {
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
