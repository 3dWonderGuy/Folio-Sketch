// The basic value types every other part of Folio-Sketch passes around.
//
// Read this file first. There are three kinds of point, each with one job:
//
//   Point2D           just a place: x and y
//   StylusInputPoint  the input: a place, plus what the pen reported there
//        |            InkEngine smooths it and works out a thickness
//        v
//   StrokePoint       the outcome: a point of the ink, with its radius
//        |            a pipeline turns points into something to draw
//        v
//   capsules, outlines, raster dabs
//
// Each kind is built on the one before it, so x and y are declared only once.
// InfillStyle says how a closed shape is filled. How a stroke looks is a Brush
// (engine/brush/brush.hpp).
// All positions and sizes are in world millimeters, independent of zoom and screen density.

#ifndef FOLIO_CORE_INK_STROKE_DATA_HPP_
#define FOLIO_CORE_INK_STROKE_DATA_HPP_

#include <cstdint>

namespace Folio {

// ---------------------------------------------------------------------------------------------
// Coordinates and color
// ---------------------------------------------------------------------------------------------

// A position in world millimeters. x grows to the right, y downwards. The app decides where the
// origin is and how this maps to the screen; the library has no canvas or page of its own.
// Used on its own for geometry that no pen produced: shape corners, fill outlines, hit tests.
struct Point2D {
  double x = 0.0;
  double y = 0.0;
};

// A color with 8 bits per channel, not premultiplied. Alpha 255 is opaque.
//
// Normally you give the channels one by one: ColorRgba(255, 128, 0) is solid orange.
// A color can also be packed into one number. There are two layouts, and the function names say
// which is which: FromArgb() reads 0xAARRGGBB, ToGpuRgba() writes 0xAABBGGRR.
struct ColorRgba {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;
  uint8_t a = 255;

  // Solid black.
  constexpr ColorRgba() noexcept = default;

  // From four channels, 0 to 255. Without the last one the color is solid.
  constexpr ColorRgba(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255) noexcept
      : r(r_), g(g_), b(b_), a(a_) {}

  // From a number written the usual way, alpha first: FromArgb(0xFF181A20) has red 0x18.
  [[nodiscard]] static constexpr ColorRgba FromArgb(uint32_t argb) noexcept {
    return ColorRgba(static_cast<uint8_t>((argb >> 16) & 0xFF),
                     static_cast<uint8_t>((argb >> 8) & 0xFF), static_cast<uint8_t>(argb & 0xFF),
                     static_cast<uint8_t>((argb >> 24) & 0xFF));
  }

  // For the graphics card: the bytes in memory are red, green, blue, alpha, which as a number
  // reads 0xAABBGGRR. Do not pass this to FromArgb(), or red and blue swap.
  [[nodiscard]] constexpr uint32_t ToGpuRgba() const noexcept {
    return (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(g) << 8) | static_cast<uint32_t>(r);
  }

  constexpr bool operator==(const ColorRgba& other) const noexcept = default;
};

// ---------------------------------------------------------------------------------------------
// Pen samples and stroke points
// ---------------------------------------------------------------------------------------------

// The pressure assumed when nothing says otherwise: a sample you did not set it on, or a device
// without a pressure sensor. 0.65 is a medium-firm press.
inline constexpr float kDefaultPressure = 0.65f;

// One sample from a pen, finger or mouse, before any smoothing. Your app fills this in and gives
// it to InkEngine. x and y come from Point2D.
struct StylusInputPoint : Point2D {
  // How hard the pen presses, 0 to 1. Set it below 0 if the device has no pressure sensor: the
  // engine then uses kDefaultPressure and pressure does not change the width.
  float pressure = kDefaultPressure;

  // When the sample was taken, in seconds. The starting point of the clock does not matter, only
  // the time between samples, so it must never go backwards within a stroke.
  double timestampSec = 0.0;

  // Output only: the smoothed pen speed in mm/s, set by the engine on the points it produces.
  // Whatever you put here on input is ignored.
  float speed = 0.0f;

  // How far the pen leans from upright along each axis, radians. Both 0 means upright, or a
  // device without tilt.
  float tiltX = 0.0f;
  float tiltY = 0.0f;
};

// A point of the ink: a position on the smoothed centerline of a stroke, and how wide the stroke
// is there. The engine produces these, and every pipeline draws from a list of them. The pen data
// (pressure, tilt, speed, time) is kept because brushes change their look with it.
struct StrokePoint : public StylusInputPoint {
  // Half the stroke width here, mm.
  float r = 0.25f;

  // At (0, 0), with the default width.
  constexpr StrokePoint() noexcept = default;

  // A point with only the values you know; the rest get sensible defaults, and speed stays 0.
  constexpr StrokePoint(double x_, double y_, float r_ = 0.25f, float pressure_ = kDefaultPressure,
                        float tiltX_ = 0.0f, float tiltY_ = 0.0f,
                        double timestampSec_ = 0.0) noexcept {
    x = x_;
    y = y_;
    r = r_;
    pressure = pressure_;
    timestampSec = timestampSec_;
    tiltX = tiltX_;
    tiltY = tiltY_;
  }
};

// ---------------------------------------------------------------------------------------------
// Stroke style
// ---------------------------------------------------------------------------------------------

// How the line is broken up along its length.
enum class StrokePattern : uint8_t {
  Solid = 0,
  Dashed,
  Dotted,
  DashDot,
  // A special look that none of the above describes, such as a pencil, snow or water. The brush or
  // effect draws it; code that only knows the line patterns draws a solid line.
  Custom
};

// ---------------------------------------------------------------------------------------------
// Fill style
// ---------------------------------------------------------------------------------------------

// What goes inside a closed shape.
enum class InfillType : uint8_t {
  None = 0,         // Nothing: outline only
  Solid,            // One color; its alpha sets how see-through it is
  HatchDiagonal,    // Parallel lines at 45 degrees
  HatchCross,       // Lines at 45 degrees in both directions
  HatchHorizontal,  // Horizontal lines
  HatchVertical,    // Vertical lines
  HatchDots,        // Rows of dots, every other row shifted by half a step
  LinearGradient,   // Blends from color to color2 in the direction of angleDeg
  RadialGradient,   // Blends from color in the middle to color2 at the farthest corner
  // A fill that none of the above describes, such as bricks or a texture. Your own code draws it
  // inside the outline; BuildFill() draws nothing for it.
  Custom
};

// How a closed shape is filled. Pass it to BuildFill() in pipelines/fill/ink_fill.hpp.
struct InfillStyle {
  InfillType type = InfillType::None;

  // The fill color, the hatch and dot color, or the start of a gradient.
  ColorRgba color{0x00, 0x78, 0xD4, 0x40};

  // Where areas overlap because the outline crosses itself, such as the middle of a five-pointed
  // star: true leaves them empty, false fills them.
  bool evenOdd = false;

  // Gradients only: the color at the far end.
  ColorRgba color2{0x00, 0xC4, 0xFF, 0x20};

  // Turns the hatch lines, dot grid or linear gradient, in degrees.
  double angleDeg = 0.0;

  // Hatches and dots only: distance between lines or dot rows, mm.
  // 0 means automatic: six times the line width, and at least 2.5.
  double spacingMm = 0.0;

  // Hatches and dots only: line thickness, or dot radius, in mm.
  // 0 means automatic: 0.35 times outlineWidthMm, and at least 0.25.
  double lineWidthMm = 0.0;

  // The width of the shape's outline, mm. Only used for the automatic lineWidthMm above.
  double outlineWidthMm = 1.0;

  [[nodiscard]] bool operator==(const InfillStyle& other) const noexcept = default;
};

// ---------------------------------------------------------------------------------------------
// Hit testing
// ---------------------------------------------------------------------------------------------

// One straight piece of a finished stroke. InkEngine::BuildHitTestSegments makes a list of them, so
// that erasing and selecting can test against simple lines.
// See core/stroke_collision.hpp.
struct Segment1D {
  Point2D p0;
  Point2D p1;
  // Full width of the stroke along this piece (not the radius), mm.
  float width = 0.5f;
};

}  // namespace Folio

#endif  // FOLIO_CORE_INK_STROKE_DATA_HPP_
