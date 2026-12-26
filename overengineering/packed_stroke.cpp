// Pack and Unpack: a stroke in about a third of the memory, and back (see packed_stroke.hpp).
//
// Each value becomes a whole number between 0 and the most its type can hold, measured against the
// largest value in the stroke. Unpack does the same steps backwards.

#include "packed_stroke.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace Folio {
namespace {

static_assert(sizeof(PackedPoint) == 16);

constexpr float kFlatTilt = 1.57079633f;  // 90 degrees, in radians
constexpr float kFullPressure = 254.0f;
constexpr uint8_t kNoPressure = 255;

// A value from 0 to `largest`, as a whole number that uses the full range of T
template <typename T>
T ToSteps(double value, double largest) {
  if (largest <= 0.0) return 0;
  const double steps = std::numeric_limits<T>::max();
  return static_cast<T>(std::lround(std::clamp(value / largest, 0.0, 1.0) * steps));
}

template <typename T>
double FromSteps(T steps, double largest) {
  return largest * steps / std::numeric_limits<T>::max();
}

int8_t PackTilt(float radians) {
  return static_cast<int8_t>(std::lround(std::clamp(radians / kFlatTilt, -1.0f, 1.0f) * 127.0f));
}

float UnpackTilt(int8_t steps) { return kFlatTilt * static_cast<float>(steps) / 127.0f; }

uint8_t PackPressure(float pressure) {
  if (pressure < 0.0f) return kNoPressure;
  return static_cast<uint8_t>(std::lround(std::min(pressure, 1.0f) * kFullPressure));
}

float UnpackPressure(uint8_t steps) {
  return steps == kNoPressure ? -1.0f : static_cast<float>(steps) / kFullPressure;
}

}  // namespace

PackedStroke Pack(const Stroke& stroke) {
  PackedStroke packed;
  packed.brush = stroke.brush;
  packed.shape = stroke.shape;
  packed.endTimeSec = stroke.endTimeSec;
  if (stroke.points.empty()) return packed;

  // What the whole line has in common
  const StrokePoint& first = stroke.points.front();
  packed.startX = first.x;
  packed.startY = first.y;
  packed.startTimeSec = first.timestampSec;
  for (const StrokePoint& point : stroke.points) {
    packed.durationSec =
        std::max(packed.durationSec, static_cast<float>(point.timestampSec - first.timestampSec));
    packed.maxRadius = std::max(packed.maxRadius, point.r);
    packed.maxSpeed = std::max(packed.maxSpeed, point.speed);
  }

  // What changes from point to point
  packed.points.reserve(stroke.points.size());
  for (const StrokePoint& point : stroke.points) {
    PackedPoint& p = packed.points.emplace_back();
    p.x = static_cast<float>(point.x - first.x);
    p.y = static_cast<float>(point.y - first.y);
    p.radius = ToSteps<uint16_t>(point.r, packed.maxRadius);
    p.time = ToSteps<uint16_t>(point.timestampSec - first.timestampSec, packed.durationSec);
    p.pressure = PackPressure(point.pressure);
    p.speed = ToSteps<uint8_t>(point.speed, packed.maxSpeed);
    p.tiltX = PackTilt(point.tiltX);
    p.tiltY = PackTilt(point.tiltY);
  }
  return packed;
}

Stroke Unpack(const PackedStroke& packed) {
  Stroke stroke;
  stroke.brush = packed.brush;
  stroke.shape = packed.shape;
  stroke.endTimeSec = packed.endTimeSec;

  stroke.points.reserve(packed.points.size());
  for (const PackedPoint& p : packed.points) {
    StrokePoint& point = stroke.points.emplace_back();
    point.x = packed.startX + p.x;
    point.y = packed.startY + p.y;
    point.r = static_cast<float>(FromSteps(p.radius, packed.maxRadius));
    point.timestampSec = packed.startTimeSec + FromSteps(p.time, packed.durationSec);
    point.pressure = UnpackPressure(p.pressure);
    point.speed = static_cast<float>(FromSteps(p.speed, packed.maxSpeed));
    point.tiltX = UnpackTilt(p.tiltX);
    point.tiltY = UnpackTilt(p.tiltY);
  }
  return stroke;
}

}  // namespace Folio
