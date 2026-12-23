#pragma once
/**
 * =========================================================================================
 * @file src/core/shape_types.hpp
 * @brief Plain data types for shape recognition results.
 * =========================================================================================
 */

#include <cstdint>
#include <vector>
#include "core/ink_stroke_data.hpp"
#include "core/shape_geometry.hpp"

namespace Folio {

/**
 * @enum RecognizedShapeType
 * @brief Categorizes recognized geometric primitive shapes.
 */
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

[[nodiscard]] inline const char* ShapeName(RecognizedShapeType type) noexcept {
    static constexpr const char* kNames[] = { "Freehand", "Line", "Circle", "Ellipse", "Triangle", "Rectangle",
                                              "Square", "Quadrilateral", "Parallelogram", "Right triangle",
                                              "Pentagon", "Star", "Heart" };
    return kNames[static_cast<size_t>(type)];
}

/**
 * @struct ShapeRecognitionResult
 * @brief Diagnostic and geometric result payload of shape classification.
 */
struct ShapeRecognitionResult {
    RecognizedShapeType type = RecognizedShapeType::None;
    bool isClosed = false;
    float confidence = 0.0f;
    ShapeDefinition shape;                    ///< What was recognized, for resizing, filling and saving
    std::vector<StrokePoint> syntheticPoints; ///< BuildShapeStroke(shape)
};

} // namespace Folio
