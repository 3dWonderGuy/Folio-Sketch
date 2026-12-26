#pragma once
// Fills a closed outline with color, a gradient, hatch lines or dots, and finds the closed loop
// that a single stroke makes.
//
// The result is triangles and capsules that any renderer can draw. For an area closed off by
// several strokes together, see region_fill.hpp. All units are world millimeters.

#include <cstdint>
#include <span>
#include <vector>
#include "core/ink_stroke_data.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio {

// Which parts count as inside when an outline crosses itself
enum class FillRule : uint8_t {
    NonZero = 0, // Everything the outline winds around (a pentagram fills completely)
    EvenOdd      // Alternates on each crossing (a pentagram has an empty middle)
};

// One corner of a triangle
struct FillVertex {
    float x = 0.0f, y = 0.0f;
    uint32_t colorRgba = 0; // Premultiplied, packed like CapsuleInstance::colorRgba
};

// A list of triangles
struct FillMesh {
    std::vector<FillVertex> vertices;
    std::vector<uint32_t> indices; // Three per triangle; triangles never overlap
    void Clear() noexcept {
        vertices.clear();
        indices.clear();
    }
};

// Appends the triangles of a closed outline to `out`. Returns false when it encloses nothing.
//
// `loop` may be hollow or cross itself; the last point joins the first by itself. `featherMm` is
// the width of a soft fading border: use about one screen pixel when nothing is drawn over the
// edge, and 0 when an outline covers it.
bool TessellateFill(std::span<const Point2D> loop, FillRule rule, uint32_t premulColorRgba, FillMesh& out,
                    double featherMm = 0.0, std::span<const std::vector<Point2D>> holes = {});

// Everything needed to draw one InfillStyle: triangles for solid and gradient fills, capsules for
// hatch lines and dots
struct FillGeometry {
    FillMesh mesh;
    std::vector<CapsuleInstance> lines; // Opaque color
    float lineOpacity = 1.0f;           // Draw `lines` as one layer at this opacity, so crossings stay even
    void Clear() noexcept {
        mesh.Clear();
        lines.clear();
        lineOpacity = 1.0f;
    }
};

// Borders inside a loop whose insides stay empty
using FillHoles = std::span<const std::vector<Point2D>>;

// Builds the fill for one outline and style. Replaces `out`. Returns false when there is nothing to
// draw. featherMm softens the edge of a solid or gradient fill (see TessellateFill). Damaged corners,
// such as NaN in a broken file, are skipped.
bool BuildFill(std::span<const Point2D> loop, const InfillStyle& style, FillGeometry& out, double featherMm = 0.0,
               FillHoles holes = {});

// Where a gradient runs, for code that draws or exports gradients itself. The start has
// InfillStyle::color and the end color2. A linear gradient runs straight from one to the other. A
// radial one spreads from the start in all directions, as far as the end.
struct GradientLine {
    Point2D start;
    Point2D end;
};
[[nodiscard]] GradientLine GetGradientLine(std::span<const Point2D> loop, const InfillStyle& style);

// Area the loop encloses, mm2
[[nodiscard]] double FillArea(std::span<const Point2D> loop, FillRule rule = FillRule::NonZero);

// Whether a point is inside the loop, for example to select a shape by tapping its fill
[[nodiscard]] bool PointInFill(std::span<const Point2D> loop, Point2D point, FillRule rule = FillRule::NonZero);

// The closed area a single stroke makes, if any. Returns false, leaving outLoop alone, when there
// is none.
//
// A stroke closes when its ends come within gapMm of each other, when one end comes that close to
// an earlier part, or when it crosses itself. Loose tails are cut off. Use about max(1, stroke
// width) for gapMm. Loops smaller than minAreaMm2 are ignored.
bool FindFillLoop(std::span<const StrokePoint> stroke, double gapMm, std::vector<Point2D>& outLoop,
                  double minAreaMm2 = 4.0);

} // namespace Folio
