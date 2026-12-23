/**
 * @file src/engine/effects/snow_simulation.cpp
 * @brief Falling snow on a coarse occupancy grid.
 *
 * Ink is rasterized into solid cells. A flake falls until the cell ahead is taken, then
 * rolls off edges like sand, so piles spread into soft heaps instead of growing spikes.
 */

#include "engine/effects/snow_simulation.hpp"
#include <algorithm>
#include <cmath>

namespace Folio {

namespace {

constexpr float kCellMm = 0.7f;
constexpr double kTickSec = 1.0 / 60.0;

uint32_t PackSnow(float alpha) noexcept {
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    const auto channel = [a](float v) { return static_cast<uint32_t>(v * a + 0.5f); };
    return channel(218.0f) | (channel(232.0f) << 8) | (channel(252.0f) << 16) | (channel(255.0f) << 24);
}

CapsuleInstance Dot(float x, float y, float radius, uint32_t color) noexcept {
    CapsuleInstance dot{};
    dot.pointA = dot.pointB = { x, y };
    dot.radii = { radius, radius };
    dot.colorRgba = dot.colorRgbaEnd = color;
    return dot;
}

} // namespace

uint64_t SnowSimulation::Key(Cell c) noexcept {
    return (static_cast<uint64_t>(static_cast<uint32_t>(c.x)) << 32) | static_cast<uint32_t>(c.y);
}

SnowSimulation::Cell SnowSimulation::CellOf(float x, float y) noexcept {
    return { static_cast<int32_t>(std::floor(x / kCellMm)), static_cast<int32_t>(std::floor(y / kCellMm)) };
}

bool SnowSimulation::Occupied(Cell c) const {
    const uint64_t key = Key(c);
    return m_solid.contains(key) || m_snow.contains(key);
}

float SnowSimulation::Random() noexcept { // xorshift32
    m_random ^= m_random << 13;
    m_random ^= m_random >> 17;
    m_random ^= m_random << 5;
    return static_cast<float>(m_random >> 8) / 16777216.0f;
}

void SnowSimulation::BeginScene() {
    // Keep how much each cloud still owes, so redrawing the scene does not stall the snowfall
    m_clouds.clear();
    m_solid.clear();
}

void SnowSimulation::AddCloud(std::span<const StrokePoint> path, float halfWidthMm) {
    if (path.empty()) return;
    Cloud cloud;
    cloud.halfWidth = halfWidthMm;
    cloud.path.reserve(path.size());
    cloud.length.reserve(path.size());
    float total = 0.0f;
    for (const auto& p : path) {
        if (!cloud.path.empty()) {
            total += static_cast<float>(std::hypot(p.x - cloud.path.back().x, p.y - cloud.path.back().y));
        }
        cloud.path.push_back({ p.x, p.y });
        cloud.length.push_back(total);
    }
    m_clouds.push_back(std::move(cloud));
}

void SnowSimulation::AddSolid(Point2D a, Point2D b, float radiusMm) {
    // Thin ink is widened so a flake cannot slip between the cells of a diagonal line
    const float r = std::max(radiusMm, 0.75f * kCellMm);
    const float ax = static_cast<float>(a.x), ay = static_cast<float>(a.y);
    const float dx = static_cast<float>(b.x) - ax, dy = static_cast<float>(b.y) - ay;
    const float lengthSq = dx * dx + dy * dy;

    const Cell lo = CellOf(std::min(ax, ax + dx) - r, std::min(ay, ay + dy) - r);
    const Cell hi = CellOf(std::max(ax, ax + dx) + r, std::max(ay, ay + dy) + r);
    for (int32_t cy = lo.y; cy <= hi.y; ++cy) {
        for (int32_t cx = lo.x; cx <= hi.x; ++cx) {
            const float px = (static_cast<float>(cx) + 0.5f) * kCellMm - ax;
            const float py = (static_cast<float>(cy) + 0.5f) * kCellMm - ay;
            const float t = lengthSq > 1e-8f ? std::clamp((px * dx + py * dy) / lengthSq, 0.0f, 1.0f) : 0.0f;
            const float ox = px - dx * t, oy = py - dy * t;
            if (ox * ox + oy * oy <= r * r) m_solid.insert(Key({ cx, cy }));
        }
    }
}

void SnowSimulation::EndScene() {
    // Bottom first, so a heap whose support is gone comes down as a whole
    std::sort(m_settled.begin(), m_settled.end(), [](Cell a, Cell b) { return a.y > b.y; });
    m_snow.clear();
    std::vector<Cell> kept;
    kept.reserve(m_settled.size());
    for (const Cell c : m_settled) {
        if (m_solid.contains(Key(c))) continue;
        if (Occupied({ c.x, c.y + 1 })) {
            kept.push_back(c);
            m_snow.insert(Key(c));
        } else {
            Flake flake;
            flake.x = (static_cast<float>(c.x) + 0.5f) * kCellMm;
            flake.y = flake.startY = (static_cast<float>(c.y) + 0.5f) * kCellMm;
            flake.speed = 0.8f + 0.4f * Random();
            flake.phase = 6.2832f * Random();
            m_falling.push_back(flake);
        }
    }
    m_settled = std::move(kept);
}

void SnowSimulation::Release(Cloud& cloud) {
    const float along = Random() * cloud.length.back();
    const auto it = std::lower_bound(cloud.length.begin(), cloud.length.end(), along);
    const size_t i = std::min(static_cast<size_t>(it - cloud.length.begin()), cloud.path.size() - 1);
    const Point2D b = cloud.path[i];
    const Point2D a = cloud.path[i > 0 ? i - 1 : 0];
    const float span = i > 0 ? cloud.length[i] - cloud.length[i - 1] : 0.0f;
    const float t = span > 1e-5f ? (along - cloud.length[i - 1]) / span : 1.0f;

    Flake flake;
    flake.x = static_cast<float>(a.x + (b.x - a.x) * t) + (Random() - 0.5f) * cloud.halfWidth;
    flake.y = flake.startY = static_cast<float>(a.y + (b.y - a.y) * t) + cloud.halfWidth;
    flake.size = 0.65f + 0.7f * Random();
    flake.speed = 0.7f + 0.6f * Random();
    flake.phase = 6.2832f * Random();
    flake.buried = Occupied(CellOf(flake.x, flake.y));
    m_falling.push_back(flake);
}

void SnowSimulation::Settle(Cell c, const Flake& flake) {
    // Roll off edges: move down and sideways while that side is open
    for (int step = 0; step < 16; ++step) {
        const bool left = !Occupied({ c.x - 1, c.y }) && !Occupied({ c.x - 1, c.y + 1 });
        const bool right = !Occupied({ c.x + 1, c.y }) && !Occupied({ c.x + 1, c.y + 1 });
        if (!left && !right) break;
        const bool goLeft = left && (!right || Random() < 0.5f);
        c = { c.x + (goLeft ? -1 : 1), c.y + 1 };
        if (!Occupied({ c.x, c.y + 1 })) { // rolled over the edge: keep falling from there
            Flake moved = flake;
            moved.x = (static_cast<float>(c.x) + 0.5f) * kCellMm;
            moved.y = (static_cast<float>(c.y) + 0.5f) * kCellMm;
            m_falling.push_back(moved);
            return;
        }
    }

    const int deepest = std::max(1, static_cast<int>(settings.maxPileMm / kCellMm));
    int depth = 0;
    while (depth < deepest && m_snow.contains(Key({ c.x, c.y + 1 + depth }))) ++depth;
    // A full heap swallows the flake
    if (depth >= deepest || static_cast<int>(m_settled.size()) >= settings.maxSettled) return;
    m_snow.insert(Key(c));
    m_settled.push_back(c);
}

void SnowSimulation::Tick(float dt) {
    for (auto& cloud : m_clouds) {
        cloud.owed += settings.flakesPerSecPer100Mm * std::max(cloud.length.back(), 10.0f) / 100.0f * dt;
        for (; cloud.owed >= 1.0f; cloud.owed -= 1.0f) {
            if (static_cast<int>(m_falling.size()) < settings.maxFalling) Release(cloud);
        }
    }

    // Settle appends to m_falling, so work through the flakes that were there at the start
    std::vector<Flake> current;
    current.swap(m_falling);
    for (Flake& f : current) {
        f.age += dt;
        const Cell here = CellOf(f.x, f.y);
        float nx = f.x + settings.swayMmPerSec * std::sin(f.age * 1.7f + f.phase) * dt;
        const float ny = f.y + std::min(settings.fallSpeedMmPerSec * f.speed * dt, 0.9f * kCellMm);

        const bool taken = Occupied(here);
        if (taken && !f.buried) { // another flake, or new ink, arrived where this one is: land on top of it
            const Cell above{ here.x, here.y - 1 };
            if (!Occupied(above)) Settle(above, f);
            continue;
        }
        if (!taken) {
            f.buried = false;
            const bool supported = Occupied({ here.x, here.y + 1 });
            if (Occupied(CellOf(nx, ny)) && !supported) nx = f.x; // brushed a side: drop past it
            if (Occupied(CellOf(nx, ny))) {
                Settle(here, f);
                continue;
            }
        }
        f.x = nx;
        f.y = ny;
        if (f.y - f.startY < settings.maxFallMm) m_falling.push_back(f);
    }
}

void SnowSimulation::Step(double dtSec) {
    m_pendingSec = std::min(m_pendingSec + std::max(dtSec, 0.0), 0.1);
    for (; m_pendingSec >= kTickSec; m_pendingSec -= kTickSec) Tick(static_cast<float>(kTickSec));
}

void SnowSimulation::BuildInstances(std::vector<CapsuleInstance>& out, bool falling) const {
    out.clear();
    out.reserve(m_settled.size() + (falling ? m_falling.size() : 0));
    const float radius = settings.flakeRadiusMm;
    for (const Cell c : m_settled) {
        // A fixed nudge per cell hides the grid
        const uint32_t h = static_cast<uint32_t>(c.x) * 73856093u ^ static_cast<uint32_t>(c.y) * 19349663u;
        const float jx = (static_cast<float>(h & 0xFF) / 255.0f - 0.5f) * 0.4f * kCellMm;
        const float jy = (static_cast<float>((h >> 8) & 0xFF) / 255.0f - 0.5f) * 0.25f * kCellMm;
        out.push_back(Dot((static_cast<float>(c.x) + 0.5f) * kCellMm + jx,
                          (static_cast<float>(c.y) + 0.5f) * kCellMm + jy, radius * 1.2f, PackSnow(1.0f)));
    }
    if (!falling) return;
    for (const Flake& f : m_falling) {
        const float left = 1.0f - (f.y - f.startY) / std::max(settings.maxFallMm, 1.0f);
        out.push_back(Dot(f.x, f.y, radius * f.size, PackSnow(left / 0.2f)));
    }
}

void SnowSimulation::Clear() {
    m_falling.clear();
    m_settled.clear();
    m_snow.clear();
    m_pendingSec = 0.0;
}

} // namespace Folio
