#pragma once
// What the shape recognizer answers: which shape a drawing looks like, how sure it is, and the
// perfect version of it. The recognizer itself is in engine/post_processing/shape_recognizer.hpp.

#include <cstdint>
#include <vector>
#include "core/ink_stroke_data.hpp"
#include "core/shape_geometry.hpp"

namespace Folio {

// The shapes that can be recognized
enum class RecognizedShapeType : uint8_t {
    None = 0,
    Line,
    Circle,
    Ellipse,
    Triangle,
    Rectangle,
    Square,
    Quadrilateral, // Trapezoid / irregular 4-gon
    Parallelogram, // includes diamonds
    RightTriangle,
    Pentagon,
    Star,
    Heart
};

// The name of a shape, for menus and logs. The names are in the order of the enum above, so change
// both together.
[[nodiscard]] inline const char* ShapeName(RecognizedShapeType type) noexcept {
    static constexpr const char* kNames[] = { "Freehand", "Line", "Circle", "Ellipse", "Triangle", "Rectangle",
                                              "Square", "Quadrilateral", "Parallelogram", "Right triangle",
                                              "Pentagon", "Star", "Heart" };
    return kNames[static_cast<size_t>(type)];
}

// The answer. When nothing was recognized, type is None and the rest means nothing.
struct ShapeRecognitionResult {
    RecognizedShapeType type = RecognizedShapeType::None;
    bool isClosed = false;                    // False only for a line
    float confidence = 0.0f;                  // How sure it is, 0 to 1
    ShapeDefinition shape;                    // What was recognized, for resizing, filling and saving
    std::vector<StrokePoint> syntheticPoints; // The perfect shape as stroke points, ready to draw
};

} // namespace Folio
