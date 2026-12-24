#pragma once
/**
 * =========================================================================================
 * @file src/engine/effects/snow_simulation.hpp
 * @brief Snow that falls from cloud strokes and collects on the ink below.
 * =========================================================================================
 *
 * The host says where the clouds are and what is solid (world millimetres, +Y down),
 * advances time with Step, and draws the capsules from BuildInstances. Flakes are
 * decoration: nothing here needs to be saved with a document.
 *
 *   snow.BeginScene();                 // whenever the document changes
 *   snow.AddCloud(cloudPoints, 3.5f);
 *   snow.AddSolid(a, b, radius);       // every other piece of ink
 *   snow.EndScene();
 *   snow.Step(frameSeconds);           // every frame
 *   snow.BuildInstances(instances);
 */

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_set>
#include <vector>
#include "core/ink_stroke_data.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio {

struct SnowSettings {
    float flakeRadiusMm        = 0.45f;
    float fallSpeedMmPerSec    = 14.0f;
    float swayMmPerSec         = 4.0f;   ///< Side-to-side drift
    float flakesPerSecPer100Mm = 30.0f;  ///< Snowfall from 100 mm of cloud
    float maxFallMm            = 150.0f; ///< A flake that has hit nothing by then is gone
    float maxPileMm            = 4.0f;   ///< Deepest snow that builds up on anything
    int   maxFalling           = 1500;
    int   maxSettled           = 5000;
};

class SnowSimulation {
public:
    SnowSettings settings;

    /// Forgets the clouds and solids. Settled snow is kept until EndScene checks its support.
    void BeginScene();
    /// A cloud along `path`; snow leaves it `halfWidthMm` below the path.
    void AddCloud(std::span<const StrokePoint> path, float halfWidthMm);
    /// A capsule that snow lands on.
    void AddSolid(Point2D a, Point2D b, float radiusMm);
    /// Settled snow that lost its support falls again; snow that was drawn over is removed.
    void EndScene();

    void Step(double dtSec);
    /// Replaces `out` with one round capsule per flake. `falling` false leaves only settled snow.
    void BuildInstances(std::vector<CapsuleInstance>& out, bool falling = true) const;
    /// Removes all snow. Clouds and solids stay.
    void Clear();

    [[nodiscard]] bool HasClouds() const noexcept { return !m_clouds.empty(); }
    [[nodiscard]] size_t FallingCount() const noexcept { return m_falling.size(); }
    [[nodiscard]] size_t SettledCount() const noexcept { return m_settled.size(); }

private:
    struct Cell { int32_t x = 0, y = 0; };
    struct Flake {
        float x = 0, y = 0, startY = 0, age = 0;
        float size = 1, speed = 1, phase = 0; ///< Per-flake variation
        bool  buried = false; ///< Born inside ink: falls out of it instead of landing
    };
    struct Cloud {
        std::vector<Point2D> path;
        std::vector<float>   length; ///< Cumulative, per path point
        float halfWidth = 0;
        float owed = 0;              ///< Flakes not yet released
    };

    static uint64_t Key(Cell c) noexcept;
    static Cell CellOf(float x, float y) noexcept;
    bool Occupied(Cell c) const;
    float Random() noexcept; ///< [0, 1)
    void Tick(float dt);
    void Release(Cloud& cloud);
    void Settle(Cell c, const Flake& flake);

    std::vector<Cloud>           m_clouds;
    std::unordered_set<uint64_t> m_solid;
    std::unordered_set<uint64_t> m_snow;
    std::vector<Cell>            m_settled;
    std::vector<Flake>           m_falling;
    double                       m_pendingSec = 0.0;
    uint32_t                     m_random = 0x9E3779B9u;
};

} // namespace Folio
