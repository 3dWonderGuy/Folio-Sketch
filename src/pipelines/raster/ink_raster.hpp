#pragma once
// Painting with stamps, for media like pencil, charcoal and oil paint. Experimental.
//
// Instead of drawing the stroke as lines, this presses a small image (a "dab") onto the canvas
// again and again along the way, close enough together to look like one stroke. The dabs vary with
// pressure, tilt and chance, run out of paint, and can smear what is already on the canvas. The GPU
// draws each dab (folio_backends/common/gl_raster_dab_renderer).
//
// This is separate from the brushes in engine/brush/, which are drawn as capsules.

#include <cstdint>
#include <vector>
#include <span>
#include <type_traits>
#include "core/ink_config.hpp"
#include "pipelines/raster/surface_material.hpp"
#include "core/ink_stroke_data.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio {

// The picture that a dab stamps. The shader draws them; no image files are needed.
enum class RasterTipShape : uint8_t {
    RoundSoft = 0,   // Soft spot, like an airbrush
    RoundHard,       // Crisp round spot
    FlatBristle,     // Row of bristles, like a flat paint brush
    ChalkSpeckle,    // Rough speckles
    CharcoalGrain    // Coarse, uneven grain
};

// The ready-made media. See GetProBrushPreset for their settings.
enum class ProBrushPreset : uint8_t {
    HB_Pencil = 0,
    VineCharcoal,
    SoftPastel,
    OilFlatBristle,
    AcrylicImpasto,
    WatercolorWash,
    DryBrush,
    AerosolSprayCan,
    PaintSplatter,
    WetGouacheMixer,
    PaletteKnife,
    Custom
};

// One dab, laid out exactly as the GPU reads it: 32 bytes, so do not reorder the fields
struct RasterDabInstance {
    CapsuleVec2 center{};                   // Position, world mm
    float       radius        = 0.5f;       // World mm
    float       angleRad      = 0.0f;       // Rotation, radians
    uint32_t    colorRgba     = 0xFF000000u;// Premultiplied, packed for the GPU
    float       hardness      = 0.8f;       // Edge: 0 = soft, 1 = sharp
    float       grainDepth    = 0.0f;       // How much paper grain shows, 0 to 1
    float       unused        = 0.0f;       // Fills the dab up to 32 bytes
};
static_assert(sizeof(RasterDabInstance) == 32, "RasterDabInstance must stay a tightly packed 32-byte POD");
static_assert(std::is_trivially_copyable_v<RasterDabInstance>, "RasterDabInstance must be trivially copyable");

// Everything that makes one medium look different from another. Fractions run from 0 to 1 unless
// noted.
struct RasterBrushConfig {
    RasterTipShape tipShape             = RasterTipShape::RoundSoft;
    float          spacingRatio         = 0.12f; // Distance between dabs, as a part of their diameter
    float          minSpacingMm         = 0.03f; // Never closer than this, mm, or a hairline would need endless dabs
    float          hardness             = 0.8f;  // Edge: 0 = soft, 1 = sharp
    float          aspectRatio          = 1.0f;  // Thickness divided by width: 1 = round, 0.2 = flat
    float          scatterRatio         = 0.0f;  // Random shift sideways, in radii
    float          angleJitterRad       = 0.0f;  // Random turn, radians
    float          sizeJitter           = 0.0f;  // Random size change
    float          opacityJitter        = 0.0f;  // Random fading
    float          hueJitterDeg         = 0.0f;  // Random change of hue, degrees
    float          lightnessJitter      = 0.0f;  // Random change of lightness, 0 to 0.5
    bool           alignToTangent       = true;  // Turn the dab with the stroke
    bool           alignToTilt          = false; // Turn the dab the way the pen leans; goes before alignToTangent
    float          tiltSpreadMultiplier = 1.0f;  // How much wider a fully tilted pen paints: 1 = no change
    float          opacityPressure      = 1.0f;  // How much pressing lightly fades the dab
    float          grainDepth           = 0.0f;  // How much paper grain shows
    float          wetEdge              = 0.0f;  // Darker rim, like drying watercolor. Applied by the shader.
    float          chargeDistanceMm     = 0.0f;  // The brush runs dry over this distance, mm. 0 = never.
    float          minDepletedOpacity   = 0.05f; // What is left when it has run dry
    float          velocityThinning     = 0.0f;  // How much a fast stroke fades
    uint32_t       randomSeed           = 1337u; // Same seed, same "random" dabs every time
};

// Remembers how far a stroke has been painted, so a stroke in progress only needs dabs for its new
// part. Use one per stroke.
struct RasterWalkCursor {
    size_t   nextSegmentIndex   = 0;     // The next piece of the stroke to walk along
    float    distanceCarryMm    = 0.0f;  // Distance into that piece where the next dab goes, mm
    uint32_t dabCounter         = 0;     // Dabs so far; picks the random numbers for each one
    bool     emittedFirstDab    = false; // Whether the dab at the very start is there yet
    float    remainingCharge    = 1.0f;  // Paint left on the brush: 1 = full, 0 = dry
    float    traveledDistanceMm = 0.0f;  // Length of the stroke so far, mm

    // Ready for the next stroke
    constexpr void Reset() noexcept {
        nextSegmentIndex   = 0;
        distanceCarryMm    = 0.0f;
        dabCounter         = 0;
        emittedFirstDab    = false;
        remainingCharge    = 1.0f;
        traveledDistanceMm = 0.0f;
    }
};

// Turns strokes into dabs. It keeps no state, so every function is static.
class RasterDabBuilder {
public:
    // All dabs of a finished stroke. Replaces outDabs. `material` is the paper or canvas, which
    // adds grain and drag.
    static void BuildDabInstances(
        std::span<const StrokePoint> points,
        ColorRgba baseColor,
        const RasterBrushConfig& config,
        std::vector<RasterDabInstance>& outDabs,
        const SurfaceMaterial& material = SurfaceMaterial::SmoothPaper(),
        const InkingConfig* tiltConfig = nullptr);  // Null: dabs ignore tilt

    // Adds the dabs for the points that are new since the last call with the same cursor. Use it
    // while drawing. Points already painted must not change.
    static void AppendDabInstances(
        std::span<const StrokePoint> points,
        ColorRgba baseColor,
        const RasterBrushConfig& config,
        RasterWalkCursor& inoutCursor,
        std::vector<RasterDabInstance>& outDabs,
        const SurfaceMaterial& material = SurfaceMaterial::SmoothPaper(),
        const InkingConfig* tiltConfig = nullptr);  // Null: dabs ignore tilt

    // The settings of a ready-made medium
    [[nodiscard]] static RasterBrushConfig GetProBrushPreset(ProBrushPreset preset) noexcept;

    // Its name, for menus
    [[nodiscard]] static const char* GetProBrushPresetName(ProBrushPreset preset) noexcept;
};

} // namespace Folio
