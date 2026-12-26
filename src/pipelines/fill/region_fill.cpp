// The paint bucket: finds the area around a tapped point that ink closes off.
//
// It works like coloring squares on graph paper:
// 1. Lay a grid over the drawing and mark the squares covered by ink.
// 2. Widen the ink by half the allowed gap, which closes small openings.
// 3. Flood outwards from the tapped square until ink stops it. Reaching the edge of the grid means
//    the area is open.
// 4. Widen the flooded area again, so it meets the real ink and reaches a little under it.
// 5. Trace the border of the flooded squares into smooth outlines.
//
// Used by FindFillRegion (region_fill.hpp). Everything is in world millimeters.

#include "pipelines/fill/region_fill.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "core/damaged_points.hpp"
#include "core/segment_math.hpp"

namespace Folio {
namespace {

// The graph paper: w x h square cells, each `cell` mm wide, starting at `origin`. A cell is stored
// as one number, y * w + x.
struct Grid {
    int w = 0, h = 0;
    double cell = 0.0;
    Point2D origin;
    [[nodiscard]] bool Has(int x, int y) const noexcept { return x >= 0 && y >= 0 && x < w && y < h; }
    [[nodiscard]] int At(int x, int y) const noexcept { return y * w + x; }
};

// Calls mark(index) for every cell whose center is within r mm of the line from a to b. This is how
// a piece of ink is drawn onto the grid.
template <typename Mark>
void Raster(const Grid& g, Point2D a, Point2D b, double r, Mark&& mark) {
    const double ax = a.x - g.origin.x, ay = a.y - g.origin.y, dx = b.x - a.x, dy = b.y - a.y;
    const double lengthSq = dx * dx + dy * dy;
    if (!IsUsable(a) || !IsUsable(b) || !std::isfinite(r)) return; // Damaged ink
    // Only look at the cells in the box around the line, cut off at the grid edges
    const int x0 = std::max(0, static_cast<int>((std::min(ax, ax + dx) - r) / g.cell));
    const int x1 = std::min(g.w - 1, static_cast<int>((std::max(ax, ax + dx) + r) / g.cell));
    const int y0 = std::max(0, static_cast<int>((std::min(ay, ay + dy) - r) / g.cell));
    const int y1 = std::min(g.h - 1, static_cast<int>((std::max(ay, ay + dy) + r) / g.cell));
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const double px = (x + 0.5) * g.cell - ax, py = (y + 0.5) * g.cell - ay;
            // t is where on the line the nearest spot is: 0 at a, 1 at b. A line of no length is
            // just the point a.
            const double t = NearestOnSegment(px, py, dx, dy, lengthSq);
            if (std::hypot(px - dx * t, py - dy * t) <= r) mark(g.At(x, y));
        }
    }
}

// The steps to the eight neighbours of a cell. The first four share a side with it, the last four
// only touch at a corner.
constexpr int kDx[8] = {1, 0, -1, 0, 1, -1, -1, 1};
constexpr int kDy[8] = {0, 1, 0, -1, 1, 1, -1, -1};

// Area of a loop, mm2. The sign tells which way round it runs: outer borders come out positive and
// holes negative.
double SignedArea(const std::vector<Point2D>& p) {
    double twice = 0.0;
    for (size_t i = 0; i < p.size(); ++i) {
        const Point2D a = p[i], b = p[(i + 1) % p.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return 0.5 * twice;
}

// Drops the points that hardly bend the line (Ramer-Douglas-Peucker). It finds the point farthest
// from the straight line between first and last. If that is more than `tolerance` away the point
// matters, so both halves are checked the same way; otherwise only the first point is kept. Indexes
// wrap around, so the end of a loop can be reached as p.size().
void Keep(const std::vector<Point2D>& p, size_t first, size_t last, double tolerance, std::vector<Point2D>& out) {
    const Point2D a = p[first % p.size()], b = p[last % p.size()];
    const double dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
    double worst = 0.0;
    size_t at = first;
    for (size_t i = first + 1; i < last; ++i) {
        const Point2D q = p[i % p.size()];
        // When both ends are the same spot there is no line to measure from, so measure from the
        // spot
        const double d = length > 1e-9 ? std::abs(dx * (q.y - a.y) - dy * (q.x - a.x)) / length
                                       : std::hypot(q.x - a.x, q.y - a.y);
        if (d > worst) {
            worst = d;
            at = i;
        }
    }
    if (worst > tolerance) {
        Keep(p, first, at, tolerance, out);
        Keep(p, at, last, tolerance, out);
    } else {
        out.push_back(a);
    }
}

// A traced loop follows the squares like a staircase. This smooths the steps away and then drops
// the points that are no longer needed.
std::vector<Point2D> Tidy(const std::vector<Point2D>& raw, double cell) {
    // Move every point towards the average of its two neighbours
    std::vector<Point2D> soft(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        const Point2D a = raw[(i + raw.size() - 1) % raw.size()], b = raw[i], c = raw[(i + 1) % raw.size()];
        soft[i] = {0.25 * a.x + 0.5 * b.x + 0.25 * c.x, 0.25 * a.y + 0.5 * b.y + 0.25 * c.y};
    }
    // A loop has no ends to simplify between, so cut it in two at the point farthest from the start
    size_t far = 0;
    for (size_t i = 1; i < soft.size(); ++i) {
        if (std::hypot(soft[i].x - soft[0].x, soft[i].y - soft[0].y) >
            std::hypot(soft[far].x - soft[0].x, soft[far].y - soft[0].y)) far = i;
    }
    std::vector<Point2D> out;
    Keep(soft, 0, far, 0.45 * cell, out);
    Keep(soft, far, soft.size(), 0.45 * cell, out);
    return out;
}

// Walks around the marked cells and returns their borders as loops. The outer border has a positive
// area, holes a negative one.
std::vector<std::vector<Point2D>> Trace(const Grid& g, const std::vector<uint32_t>& inside) {
    const int stride = g.w + 1;
    std::unordered_map<int, uint8_t> sides; // corner -> directions to walk (bits)
    // Collect every cell side that has a marked cell on one side and an unmarked one on the other
    for (int y = 0; y < g.h; ++y) {
        for (int x = 0; x < g.w; ++x) {
            if (!inside[g.At(x, y)]) continue;
            const auto out = [&](int nx, int ny) { return !g.Has(nx, ny) || !inside[g.At(nx, ny)]; };
            if (out(x, y - 1)) sides[y * stride + x] |= 1;             // top, going +x
            if (out(x + 1, y)) sides[y * stride + x + 1] |= 2;         // right, going +y
            if (out(x, y + 1)) sides[(y + 1) * stride + x + 1] |= 4;   // bottom, going -x
            if (out(x - 1, y)) sides[(y + 1) * stride + x] |= 8;       // left, going -y
        }
    }
    // Follow the sides from corner to corner until each loop is back where it started
    std::vector<std::vector<Point2D>> loops;
    for (auto& [start, bits] : sides) {
        while (bits) {
            int corner = start, d = 0;
            // Pick any direction that has not been walked yet
            while (!(bits & (1 << d))) ++d;
            std::vector<Point2D> loop;
            for (;;) {
                sides[corner] &= static_cast<uint8_t>(~(1 << d));
                loop.push_back({g.origin.x + (corner % stride) * g.cell, g.origin.y + (corner / stride) * g.cell});
                corner += kDx[d] + kDy[d] * stride;
                const uint8_t next = sides[corner];
                if (!next) break; // Nothing left to follow: the loop is closed
                // Where two cells touch at a corner, turning towards the area keeps them apart
                for (const int turn : {1, 0, 3, 2}) {
                    if (next & (1 << ((d + turn) % 4))) {
                        d = (d + turn) % 4;
                        break;
                    }
                }
            }
            if (loop.size() >= 4) loops.push_back(std::move(loop));
        }
    }
    return loops;
}

} // namespace

namespace {

// Does the steps listed at the top of this file for one gap size. `blocked` is set when the tapped
// spot is too narrow for that gap, so FindFillRegion can try again without one.
FillRegion Flood(std::span<const FillBarrier> barriers, Point2D point, const RegionFillSettings& settings,
                 bool& blocked) {
    blocked = false;
    FillRegion region;
    if (barriers.empty()) return region;

    // The box around all the ink, with some empty space added so paint can run out at the sides
    Point2D lo{1e18, 1e18}, hi{-1e18, -1e18};
    for (const auto& s : barriers) {
        for (const Point2D p : {s.a, s.b}) {
            lo = {std::min(lo.x, p.x - s.radiusMm), std::min(lo.y, p.y - s.radiusMm)};
            hi = {std::max(hi.x, p.x + s.radiusMm), std::max(hi.y, p.y + s.radiusMm)};
        }
    }
    const double margin = settings.gapMm + 2.0;
    lo = {lo.x - margin, lo.y - margin};
    hi = {hi.x + margin, hi.y + margin};
    // Tapped outside the drawing
    if (point.x <= lo.x || point.y <= lo.y || point.x >= hi.x || point.y >= hi.y) return region;

    // Bigger drawings get bigger cells, which keeps the grid at about 4 million cells at most
    Grid g;
    g.cell = std::max({settings.cellMm, 0.05, std::sqrt((hi.x - lo.x) * (hi.y - lo.y) / 4.0e6)});
    g.w = static_cast<int>(std::ceil((hi.x - lo.x) / g.cell));
    g.h = static_cast<int>(std::ceil((hi.y - lo.y) / g.cell));
    g.origin = lo;
    const size_t cells = static_cast<size_t>(g.w) * static_cast<size_t>(g.h);

    // Step 1 and 2: draw the ink twice, once as it is and once widened
    std::vector<int32_t> ink(cells, -1);    // Which barrier covers the cell, -1 = none
    std::vector<uint8_t> closed(cells, 0);  // ink widened to seal the gaps
    for (size_t i = 0; i < barriers.size(); ++i) {
        const auto& s = barriers[i];
        const double r = std::max(s.radiusMm, 0.75 * g.cell); // no leaks between diagonal cells
        Raster(g, s.a, s.b, r, [&](int at) { ink[at] = static_cast<int32_t>(i); });
        Raster(g, s.a, s.b, r + 0.5 * settings.gapMm, [&](int at) { closed[at] = 1; });
    }

    const int seed = g.At(static_cast<int>((point.x - lo.x) / g.cell), static_cast<int>((point.y - lo.y) / g.cell));
    region.status = RegionStatus::OnInk;
    if (ink[seed] >= 0) return region;

    // The tap can be on clear paper but inside the widened ink, just next to a line. Then search
    // outwards for the nearest cell that is clear of it and start there.
    int start = seed;
    if (closed[start]) {
        std::vector<int> queue{seed};
        std::vector<uint8_t> seen(cells, 0);
        seen[seed] = 1;
        // Give up after a few gap widths: anything farther is no longer where the user tapped
        const size_t limit = static_cast<size_t>(std::pow(settings.gapMm / g.cell + 2.0, 2.0)) * 4;
        for (size_t head = 0; head < queue.size() && queue.size() < limit && closed[start]; ++head) {
            for (int d = 0; d < 4; ++d) {
                const int x = queue[head] % g.w + kDx[d], y = queue[head] / g.w + kDy[d];
                if (!g.Has(x, y)) continue;
                const int at = g.At(x, y);
                if (seen[at] || ink[at] >= 0) continue;
                seen[at] = 1;
                queue.push_back(at);
                if (!closed[at]) {
                    start = at;
                    break;
                }
            }
        }
        if (closed[start]) {
            blocked = true;
            return region;
        }
    }

    // Step 3: the flood. `queue` holds every cell reached so far; each one adds its free
    // neighbours.
    std::vector<uint8_t> flooded(cells, 0);
    std::vector<int> queue{start};
    flooded[start] = 1;
    for (size_t head = 0; head < queue.size(); ++head) {
        const int x = queue[head] % g.w, y = queue[head] / g.w;
        // Paint reached the edge of the grid, so the ink does not close this area off
        if (x == 0 || y == 0 || x == g.w - 1 || y == g.h - 1) {
            region.status = RegionStatus::Unbounded;
            return region;
        }
        for (int d = 0; d < 4; ++d) {
            const int at = g.At(x + kDx[d], y + kDy[d]);
            if (flooded[at] || closed[at]) continue;
            flooded[at] = 1;
            queue.push_back(at);
        }
    }

    // Step 4: widen the flooded area back out to the ink, and a little under it. `disc` is the
    // round patch of cells stamped around each border cell.
    std::vector<uint8_t> mask = flooded;
    const double grow = (0.5 * settings.gapMm + settings.overlapMm) / g.cell;
    const int reach = static_cast<int>(std::ceil(grow));
    std::vector<std::pair<int, int>> disc;
    for (int dy = -reach; dy <= reach; ++dy) {
        for (int dx = -reach; dx <= reach; ++dx) {
            if (dx * dx + dy * dy <= grow * grow + 0.5) disc.emplace_back(dx, dy);
        }
    }
    for (const int at : queue) {
        const int x = at % g.w, y = at / g.w;
        // A cell surrounded by paint has nothing to widen
        if (flooded[at - 1] && flooded[at + 1] && flooded[at - g.w] && flooded[at + g.w]) continue;
        for (const auto& [dx, dy] : disc) {
            if (g.Has(x + dx, y + dy)) mask[g.At(x + dx, y + dy)] = 1;
        }
    }

    // Widening the ink also kept paint out of sharp corners. Small pockets left between the paint
    // and the ink are filled here. A pocket that leads on to open space, or is too large, is left
    // alone.
    if (settings.gapMm > 0.0) {
        const size_t largest = static_cast<size_t>(std::max(12.0, 6.0 * settings.gapMm * settings.gapMm) / (g.cell * g.cell));
        std::vector<uint8_t> seen(cells, 0); // 1 = open space, 2 = in the pocket being measured
        std::vector<int> pocket;
        std::vector<int> rim;
        for (size_t i = 0; i < cells; ++i) {
            if (mask[i]) rim.push_back(static_cast<int>(i));
        }
        for (const int at : rim) {
            for (int side = 0; side < 4; ++side) {
                const int first = at + kDx[side] + kDy[side] * g.w;
                if (mask[first] || ink[first] >= 0 || seen[first]) continue;
                pocket.assign(1, first);
                seen[first] = 2;
                bool open = false;
                for (size_t head = 0; head < pocket.size() && !open; ++head) {
                    for (int d = 0; d < 4 && !open; ++d) {
                        const int x = pocket[head] % g.w + kDx[d], y = pocket[head] / g.w + kDy[d];
                        if (!g.Has(x, y)) { open = true; break; } // Ran off the grid
                        const int to = g.At(x, y);
                        if (mask[to] || ink[to] >= 0 || seen[to] == 2) continue;
                        if (seen[to] == 1) { open = true; break; } // Joins space known to be open
                        seen[to] = 2;
                        pocket.push_back(to);
                        open = pocket.size() > largest;
                    }
                }
                // Closed pockets become paint. Open ones are remembered so they are not measured
                // twice.
                for (const int cell : pocket) {
                    if (open) seen[cell] = 1;
                    else mask[cell] = 1;
                }
            }
        }
    }

    // Tuck the edge under the ink everywhere, pockets included, so tracing and smoothing leave no
    // thin gaps along it. Only ink cells, and single cells walled in by ink, are added, so nothing
    // leaks.
    const int passes = std::max(1, static_cast<int>(std::ceil(settings.overlapMm / g.cell)));
    std::vector<int> under;
    for (int pass = 0; pass < passes; ++pass) {
        under.clear();
        for (int y = 1; y < g.h - 1; ++y) {
            for (int x = 1; x < g.w - 1; ++x) {
                const int at = g.At(x, y);
                if (mask[at]) continue;
                bool touches = false;
                for (int d = 0; d < 8; ++d) touches |= mask[g.At(x + kDx[d], y + kDy[d])] != 0;
                if (!touches) continue;
                bool walled = true;
                for (int d = 0; d < 4; ++d) {
                    const int to = g.At(x + kDx[d], y + kDy[d]);
                    walled &= mask[to] || ink[to] >= 0;
                }
                if (ink[at] >= 0 || walled) under.push_back(at);
            }
        }
        for (const int at : under) mask[at] = 1;
    }

    // Number the cells by how many steps the paint needs to reach them, for the spreading
    // animation. Using four neighbours on one step and eight on the next makes it spread in a rough
    // circle instead of a diamond.
    region.reachedAt.assign(cells, 0);
    region.reachedAt[start] = 1;
    std::vector<int> front{start}, next;
    size_t count = 1;
    for (uint32_t step = 2; !front.empty(); ++step) {
        next.clear();
        for (const int from : front) {
            for (int d = 0; d < ((step & 1) ? 8 : 4); ++d) {
                const int x = from % g.w + kDx[d], y = from / g.w + kDy[d];
                if (!g.Has(x, y)) continue;
                const int at = g.At(x, y);
                if (!mask[at] || region.reachedAt[at]) continue;
                region.reachedAt[at] = step;
                next.push_back(at);
            }
        }
        count += next.size();
        if (!next.empty()) region.steps = step;
        front.swap(next);
    }
    // The paint never came back to the tapped cell: that spot is narrower than the gap
    blocked = !mask[seed];
    region.gridWidth = g.w;
    region.gridHeight = g.h;
    region.cellMm = g.cell;
    region.origin = g.origin;
    region.areaMm2 = static_cast<double>(count) * g.cell * g.cell;

    // List the strokes that border the area, so the caller knows which ones closed it
    std::vector<uint8_t> touched(barriers.size(), 0);
    for (int y = 1; y < g.h - 1; ++y) {
        for (int x = 1; x < g.w - 1; ++x) {
            const int at = g.At(x, y);
            if (ink[at] < 0) continue;
            if (region.reachedAt[at] || region.reachedAt[at - 1] || region.reachedAt[at + 1] ||
                region.reachedAt[at - g.w] || region.reachedAt[at + g.w]) touched[ink[at]] = 1;
        }
    }
    for (size_t i = 0; i < barriers.size(); ++i) {
        if (touched[i]) region.sources.push_back(barriers[i].source);
    }
    std::sort(region.sources.begin(), region.sources.end());
    region.sources.erase(std::unique(region.sources.begin(), region.sources.end()), region.sources.end());

    // Step 5: the largest loop is the outline. The negative ones are holes, kept only when big
    // enough to matter.
    double outerArea = 0.0;
    for (const auto& raw : Trace(g, region.reachedAt)) {
        const double area = SignedArea(raw);
        if (area > outerArea) {
            outerArea = area;
            region.outline = Tidy(raw, g.cell);
        } else if (-area >= settings.minHoleMm2) {
            region.holes.push_back(Tidy(raw, g.cell));
        }
    }

    region.status = region.outline.size() < 3 || region.areaMm2 < settings.minAreaMm2 ? RegionStatus::TooSmall
                    : region.areaMm2 > settings.maxAreaMm2                            ? RegionStatus::TooBig
                                                                                      : RegionStatus::Ok;
    return region;
}

} // namespace

// Tries with the gap first. If the tapped spot is narrower than the gap, tries again without one.
FillRegion FindFillRegion(std::span<const FillBarrier> barriers, Point2D point, const RegionFillSettings& settings) {
    bool blocked = false;
    FillRegion region = Flood(barriers, point, settings, blocked);
    if (!blocked || settings.gapMm <= 0.0) return region;
    // Fill exactly what the ink closes off. The minimum size is lowered too, because a spot this
    // narrow is small.
    RegionFillSettings exact = settings;
    exact.gapMm = 0.0;
    exact.minAreaMm2 = std::min(settings.minAreaMm2, 0.5);
    bool unused = false;
    FillRegion narrow = Flood(barriers, point, exact, unused);
    return narrow.status == RegionStatus::Ok ? narrow : region;
}

// Draws the cells reached so far as horizontal bars, one capsule for each unbroken run in a row.
void BuildSpreadInstances(const FillRegion& region, double progress, uint32_t premulColorRgba,
                          std::vector<CapsuleInstance>& out) {
    out.clear();
    const uint32_t upTo = static_cast<uint32_t>(std::clamp(progress, 0.0, 1.0) * region.steps) + 1;
    const float cell = static_cast<float>(region.cellMm);
    // Every other row is enough: the bars are 2.6 cells thick, so they overlap. It halves the
    // number of capsules.
    for (int y = 0; y < region.gridHeight; y += 2) {
        const float cy = static_cast<float>(region.origin.y) + (y + 0.5f) * cell;
        int from = -1;
        for (int x = 0; x <= region.gridWidth; ++x) {
            const uint32_t at = x < region.gridWidth ? region.reachedAt[static_cast<size_t>(y) * region.gridWidth + x] : 0;
            const bool painted = at != 0 && at <= upTo;
            if (painted && from < 0) from = x;
            if (!painted && from >= 0) {
                CapsuleInstance run{};
                run.pointA = {static_cast<float>(region.origin.x) + (from + 0.5f) * cell, cy};
                run.pointB = {static_cast<float>(region.origin.x) + (x - 0.5f) * cell, cy};
                run.radii = {1.3f * cell, 1.3f * cell};
                run.colorRgba = run.colorRgbaEnd = premulColorRgba;
                out.push_back(run);
                from = -1;
            }
        }
    }
}

// Stores the outline as a custom shape. Holes are saved relative to the center and size, like the
// outline, so they follow when the shape is moved or resized.
ShapeDefinition ShapeFromRegion(const FillRegion& region) {
    if (region.outline.size() < 3) return {};
    ShapeDefinition shape = ShapeFromPolygon(ShapeKind::Custom, region.outline);
    for (const auto& hole : region.holes) {
        auto& unit = shape.unitHoles.emplace_back();
        for (const auto& p : hole) {
            unit.push_back({(p.x - shape.center.x) / shape.width, (p.y - shape.center.y) / shape.height});
        }
    }
    return shape;
}

} // namespace Folio
