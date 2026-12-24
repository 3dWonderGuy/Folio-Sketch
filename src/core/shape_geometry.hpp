#pragma once
/**
 * @file src/core/shape_geometry.hpp
 * @brief One definition of a shape: what it is, where it is, how big and how rotated.
 *
 * The same definition drives drawing (outline points), filling, resizing and saving.
 * All units are world millimetres; y grows downwards.
 */

#include <cstdint>
#include <vector>
#include "core/ink_stroke_data.hpp"

namespace Folio {

enum class ShapeKind : uint8_t {
    None = 0,
    Line,
    Rectangle,
    RoundedRectangle,
    Ellipse,          ///< A circle when width == height
    Triangle,
    RightTriangle,
    Parallelogram,
    Quadrilateral,
    RegularPolygon,   ///< `sides` corners: 4 is a diamond, 6 a hexagon
    Star,             ///< `sides` tips, valleys at `innerRatio` of the radius
    Heart,
    Custom            ///< `unitPoints` only: this is how an app adds its own shapes
};

struct ShapeDefinition {
    ShapeKind kind = ShapeKind::None;
    Point2D center;
    double width = 0.0;           ///< Size before rotation (a line's length)
    double height = 0.0;
    double rotationRad = 0.0;     ///< About `center`
    int sides = 5;
    double innerRatio = 0.4;
    double cornerRadiusMm = 4.0;
    /// Outline in a unit box (-0.5..0.5), scaled by width and height. When empty, the
    /// kind's standard outline is used.
    std::vector<Point2D> unitPoints;
    std::vector<std::vector<Point2D>> unitHoles; ///< Areas left empty, in the same unit box

    [[nodiscard]] bool IsClosed() const noexcept { return kind != ShapeKind::Line && kind != ShapeKind::None; }
};

/// Boundary in world mm, first point not repeated. Curves stay within toleranceMm of the true shape.
[[nodiscard]] std::vector<Point2D> BuildOutline(const ShapeDefinition& shape, double toleranceMm = 0.05);

/// Boundaries of the shape's holes in world mm
[[nodiscard]] std::vector<std::vector<Point2D>> BuildHoles(const ShapeDefinition& shape);

/// Outline as stroke points of one radius, closed shapes returning to the start
[[nodiscard]] std::vector<StrokePoint> BuildShapeStroke(const ShapeDefinition& shape, float radiusMm,
                                                        double toleranceMm = 0.05);

/// A definition that reproduces `vertices`, with its frame turned by rotationRad
[[nodiscard]] ShapeDefinition ShapeFromPolygon(ShapeKind kind, const std::vector<Point2D>& vertices,
                                               double rotationRad = 0.0);

/// A line from a to b
[[nodiscard]] ShapeDefinition ShapeFromLine(Point2D a, Point2D b);

/// Axis-aligned bounding box of the rotated shape
void ShapeBounds(const ShapeDefinition& shape, Point2D& outMin, Point2D& outMax);

inline void TranslateShape(ShapeDefinition& s, double dx, double dy) noexcept {
    s.center.x += dx;
    s.center.y += dy;
}

/// Scales about the centre, in the shape's own frame
inline void ScaleShape(ShapeDefinition& s, double sx, double sy) noexcept {
    s.width *= sx;
    s.height *= sy;
    s.cornerRadiusMm *= sx < sy ? sx : sy;
}

inline void RotateShape(ShapeDefinition& s, double radians) noexcept { s.rotationRad += radians; }

} // namespace Folio
