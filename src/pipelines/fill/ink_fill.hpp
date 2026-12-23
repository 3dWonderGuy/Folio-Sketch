#pragma once
/**
 * @file src/pipelines/fill/ink_fill.hpp
 * @brief Filling closed outlines: finding the loop a stroke makes, and turning a loop into triangles.
 *        Renderer independent. All units are world millimetres.
 */

#include <cstdint>
#include <span>
#include <vector>
#include "core/ink_stroke_data.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio {

enum class FillRule : uint8_t {
    NonZero = 0, ///< Everything the outline winds around (a pentagram fills completely)
    EvenOdd      ///< Alternates on each crossing (a pentagram has an empty middle)
};

struct FillVertex {
    float x = 0.0f, y = 0.0f;
    uint32_t colorRgba = 0; ///< Premultiplied, packed like CapsuleInstance::colorRgba
};

struct FillMesh {
    std::vector<FillVertex> vertices;
    std::vector<uint32_t> indices; ///< Three per triangle; triangles never overlap
    void Clear() noexcept {
        vertices.clear();
        indices.clear();
    }
};

/**
 * @brief Appends the triangles of a closed outline to `out`.
 * @param loop       Boundary, concave or self-crossing; the closing point is implied.
 * @param featherMm  Width of a fading border for anti-aliasing. Use about one screen pixel when
 *                   the fill has no outline over its edge, 0 otherwise.
 * @return false when the loop encloses nothing.
 */
bool TessellateFill(std::span<const Point2D> loop, FillRule rule, uint32_t premulColorRgba, FillMesh& out,
                    double featherMm = 0.0, std::span<const std::vector<Point2D>> holes = {});

/// Appends only the fading border that featherMm adds in TessellateFill
void AppendFillFeather(std::span<const Point2D> loop, FillRule rule, uint32_t premulColorRgba, double widthMm,
                       FillMesh& out, std::span<const std::vector<Point2D>> holes = {});

/// Everything needed to draw one InfillStyle: triangles for solid and gradient fills,
/// capsules for hatch lines and dots
struct FillGeometry {
    FillMesh mesh;
    std::vector<CapsuleInstance> lines; ///< Opaque colour
    float lineOpacity = 1.0f;           ///< Draw `lines` as one layer at this opacity, so crossings stay even
    void Clear() noexcept {
        mesh.Clear();
        lines.clear();
        lineOpacity = 1.0f;
    }
};

/// Further boundaries inside a loop that are left empty
using FillHoles = std::span<const std::vector<Point2D>>;

/// Replaces `out`. featherMm softens the edge of a fill that has no outline (see TessellateFill).
bool BuildFill(std::span<const Point2D> loop, const InfillStyle& style, FillGeometry& out, double featherMm = 0.0,
               FillHoles holes = {});

/// Area the loop encloses under the fill rule
[[nodiscard]] double FillArea(std::span<const Point2D> loop, FillRule rule = FillRule::NonZero);

[[nodiscard]] bool PointInFill(std::span<const Point2D> loop, Point2D point, FillRule rule = FillRule::NonZero);

/**
 * @brief The closed region a single stroke makes, if any.
 *
 * A stroke closes when its ends come within gapMm of each other, when one end comes that close to
 * an earlier part of the stroke, or when it crosses itself. Tails sticking out are trimmed. The result
 * is always bounded, so a fill cannot spill over the canvas.
 *
 * @param gapMm     Use about max(1, stroke width).
 * @param outLoop   The boundary, unchanged when nothing is found.
 * @param minAreaMm2 Smaller regions are ignored.
 */
bool FindFillLoop(std::span<const StrokePoint> stroke, double gapMm, std::vector<Point2D>& outLoop,
                  double minAreaMm2 = 4.0);

} // namespace Folio
