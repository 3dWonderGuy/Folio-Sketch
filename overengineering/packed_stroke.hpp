// Not part of the library and not built. Kept for the day a document has 100,000 strokes.
//
// To use it again: move both files to src/, and add packed_stroke.cpp to CMakeLists.txt.

#ifndef FOLIO_PACKED_STROKE_HPP_
#define FOLIO_PACKED_STROKE_HPP_

#include <cstdint>
#include <vector>

#include "folio_sketch.hpp"

namespace Folio {

// -------------------------------------------------------------------------------------------------
// Packed strokes
//
// The same stroke in about a third of the memory, for documents with thousands of them. What is the
// same for the whole line is stored once, and each point only holds what changes along it. Unpack a
// stroke to draw or edit it.
// -------------------------------------------------------------------------------------------------

// One point, 16 bytes instead of the 48 of a StrokePoint. The scales it needs are in PackedStroke.
struct PackedPoint {
  float x = 0.0f;        // From PackedStroke::startX, mm
  float y = 0.0f;        // From PackedStroke::startY, mm
  uint16_t radius = 0;   // 65535 is PackedStroke::maxRadius
  uint16_t time = 0;     // 0 is PackedStroke::startTimeSec, 65535 is durationSec later
  uint8_t pressure = 0;  // 0 to 254 is none to full; 255 means the device has no pressure
  uint8_t speed = 0;     // 255 is PackedStroke::maxSpeed
  int8_t tiltX = 0;      // 127 is lying flat (90 degrees), -127 flat the other way
  int8_t tiltY = 0;
};

struct PackedStroke {
  // As in Stroke
  Brush brush;
  ShapeDefinition shape;
  double endTimeSec = 0.0;

  // Where and when the line starts
  double startX = 0.0;  // mm
  double startY = 0.0;
  double startTimeSec = 0.0;

  // The largest values in the line, which the points are measured against
  float durationSec = 0.0f;
  float maxRadius = 0.0f;  // mm
  float maxSpeed = 0.0f;   // mm/s

  std::vector<PackedPoint> points;
};

// Stroke::rawPoints is not kept. The rest is rounded by amounts too small to see.
[[nodiscard]] PackedStroke Pack(const Stroke& stroke);
[[nodiscard]] Stroke Unpack(const PackedStroke& packed);

}  // namespace Folio

#endif  // FOLIO_PACKED_STROKE_HPP_
