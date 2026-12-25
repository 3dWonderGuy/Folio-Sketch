#pragma once
// Snow that falls from cloud strokes and piles up on the ink below.
//
// An optional effect: strokes work without it. The application says where the clouds are and what
// is solid, moves time forward with Step, and draws the capsules from BuildInstances. Snow is only
// decoration, so nothing here needs saving with a document. Units are world millimeters, +Y
// pointing down.
//
//    snow.BeginScene();                 // Whenever the document changes
//    snow.AddCloud(cloudPoints, 3.5f);
//    snow.AddSolid(a, b, radius);       // Every other piece of ink
//    snow.EndScene();
//    snow.Step(frameSeconds);           // Every frame
//    snow.BuildInstances(instances);

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_set>
#include <vector>
#include "core/ink_stroke_data.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio {

// How the snow looks and behaves. Can be changed at any time.
struct SnowSettings {
    float flakeRadiusMm        = 0.45f;  // Average size; each flake varies a little
    float fallSpeedMmPerSec    = 14.0f;  // Average speed; each flake varies a little
    float swayMmPerSec         = 4.0f;   // Side-to-side drift
    float flakesPerSecPer100Mm = 30.0f;  // Snowfall from 100 mm of cloud
    float maxFallMm            = 150.0f; // A flake that has hit nothing by then is gone
    float maxPileMm            = 4.0f;   // Deepest snow that builds up on anything
    int   maxFalling           = 1500;   // Most flakes in the air, which limits the work per frame
    int   maxSettled           = 5000;   // Most flakes lying still
};

// Holds the clouds, the solid ink and all the snow
class SnowSimulation {
public:
    SnowSettings settings;

    // Forgets the clouds and solids. Settled snow is kept until EndScene checks its support.
    void BeginScene();
    // A cloud along `path`; snow leaves it `halfWidthMm` below the path.
    void AddCloud(std::span<const StrokePoint> path, float halfWidthMm);
    // A capsule that snow lands on.
    void AddSolid(Point2D a, Point2D b, float radiusMm);
    // Settled snow that lost its support falls again; snow that was drawn over is removed.
    void EndScene();

    // Moves the snow forward by dtSec seconds
    void Step(double dtSec);
    // Replaces `out` with one round capsule per flake. `falling` false leaves only settled snow.
    void BuildInstances(std::vector<CapsuleInstance>& out, bool falling = true) const;
    // Removes all snow. Clouds and solids stay.
    void Clear();

    [[nodiscard]] size_t FallingCount() const noexcept { return m_falling.size(); }
    [[nodiscard]] size_t SettledCount() const noexcept { return m_settled.size(); }

private:
    // One square of the grid
    struct Cell { int32_t x = 0, y = 0; };
    // One falling flake. startY is where it began and age how long it has been falling, in seconds.
    struct Flake {
        float x = 0, y = 0, startY = 0, age = 0;
        float size = 1, speed = 1, phase = 0; // Per-flake variation
        bool  buried = false; // Born inside ink: falls out of it instead of landing
    };
    // One cloud stroke that lets snow go
    struct Cloud {
        std::vector<Point2D> path;
        std::vector<float>   length; // Cumulative, per path point
        float halfWidth = 0;
        float owed = 0;              // Flakes due but not yet released; one falls at 1
    };

    static uint64_t Key(Cell c) noexcept;
    static Cell CellOf(float x, float y) noexcept;
    bool Occupied(Cell c) const;
    float Random() noexcept; // [0, 1)
    // One fixed step for everything: release, fall, land
    void Tick(float dt);
    // Adds one flake below the cloud
    void Release(Cloud& cloud);
    // Comes to rest in cell c, or rolls off and keeps falling
    void Settle(Cell c, const Flake& flake);

    std::vector<Cloud>           m_clouds;
    std::unordered_set<uint64_t> m_solid;   // Cells covered by ink
    std::unordered_set<uint64_t> m_snow;    // Cells of m_settled, for quick lookup
    std::vector<Cell>            m_settled; // Snow lying still
    std::vector<Flake>           m_falling; // Snow in the air
    double                       m_pendingSec = 0.0; // Time not simulated yet, less than one step
    uint32_t                     m_random = 0x9E3779B9u;
};

} // namespace Folio
