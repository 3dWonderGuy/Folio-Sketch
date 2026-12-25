// Shapes: what one is, and how to turn it into points. This is the one place where each perfect
// shape is defined; drawing, resizing, filling and recognizing all start from here.
//
//   ShapeDefinition (kind, place, size, angle) -> BuildOutline -> points in world mm
//
// Lengths are world millimeters, angles radians. x grows to the right and y downwards.

#ifndef FOLIO_CORE_SHAPE_GEOMETRY_HPP_
#define FOLIO_CORE_SHAPE_GEOMETRY_HPP_

#include <cstdint>
#include <vector>

#include "core/ink_stroke_data.hpp"

namespace Folio {

// The kinds of shape the library can draw. RecognizedShapeType (shape_types.hpp) is what the
// recognizer answers with; each answer is drawn as one of these.
enum class ShapeKind : uint8_t {
  None = 0,
  Line,
  Rectangle,
  RoundedRectangle,
  Ellipse,  // A circle when width and height are equal
  Triangle,
  RightTriangle,
  Parallelogram,
  Quadrilateral,
  RegularPolygon,  // `sides` corners: 4 is a diamond, 6 a hexagon
  Star,            // `sides` tips, the dips between them at `innerRatio` of the radius
  Heart,
  Custom  // Only `unitPoints`: this is how an app adds its own shapes
};

// A shape as numbers, so that it can be moved, resized, saved and redrawn without losing quality
struct ShapeDefinition {
  ShapeKind kind = ShapeKind::None;
  Point2D center;
  double width = 0.0;  // Before rotation, mm. For a line, its length.
  double height = 0.0;
  double rotationRad = 0.0;     // About `center`
  int sides = 5;                // RegularPolygon and Star only
  double innerRatio = 0.4;      // Star only
  double cornerRadiusMm = 4.0;  // RoundedRectangle only
  // The corners in a box from -0.5 to 0.5, stretched by width and height. When empty, the
  // perfect shape of this kind is used.
  std::vector<Point2D> unitPoints;
  std::vector<std::vector<Point2D>> unitHoles;  // Areas left empty, in the same box

  // True if it has an inside that can be filled: everything except a line.
  [[nodiscard]] bool IsClosed() const noexcept {
    return kind != ShapeKind::Line && kind != ShapeKind::None;
  }
};

// The perfect Star, Heart or RegularPolygon, around (0, 0) and in its natural proportions, with
// no size or angle yet. A polygon or star has radius 1 and its first corner at the top; the heart
// is about 32 across. Empty for other kinds.
[[nodiscard]] std::vector<Point2D> PerfectOutline(ShapeKind kind, int sides = 5,
                                                  double innerRatio = 0.4);

// The edge of the shape in world mm, the first point not repeated. Curves stay within
// toleranceMm of the true shape.
[[nodiscard]] std::vector<Point2D> BuildOutline(const ShapeDefinition& shape,
                                                double toleranceMm = 0.05);

// The edges of the shape's holes, in world mm
[[nodiscard]] std::vector<std::vector<Point2D>> BuildHoles(const ShapeDefinition& shape);

// The edge as stroke points, all of one radius. A closed shape returns to its first point.
[[nodiscard]] std::vector<StrokePoint> BuildShapeStroke(const ShapeDefinition& shape,
                                                        float radiusMm, double toleranceMm = 0.05);

// A definition that reproduces these corners, for a shape turned by rotationRad
[[nodiscard]] ShapeDefinition ShapeFromPolygon(ShapeKind kind, const std::vector<Point2D>& vertices,
                                               double rotationRad = 0.0);

// A line from a to b
[[nodiscard]] ShapeDefinition ShapeFromLine(Point2D a, Point2D b);

// The smallest upright box around the rotated shape
void ShapeBounds(const ShapeDefinition& shape, Point2D& outMin, Point2D& outMax);

// Moves the shape
inline void TranslateShape(ShapeDefinition& s, double dx, double dy) noexcept {
  s.center.x += dx;
  s.center.y += dy;
}

// Stretches the shape about its center, along its own width and height
inline void ScaleShape(ShapeDefinition& s, double sx, double sy) noexcept {
  s.width *= sx;
  s.height *= sy;
  s.cornerRadiusMm *= sx < sy ? sx : sy;
}

// Turns the shape about its center
inline void RotateShape(ShapeDefinition& s, double radians) noexcept { s.rotationRad += radians; }

}  // namespace Folio

#endif  // FOLIO_CORE_SHAPE_GEOMETRY_HPP_
