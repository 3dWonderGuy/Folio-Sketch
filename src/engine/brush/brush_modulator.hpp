#pragma once
/**
 * @file src/engine/brush/brush_modulator.hpp
 * @brief Works out what a coat's rules (BrushModulator) do at one point of a stroke.
 *
 * CapsuleBuilder::BuildBrushInstances measures each point into a PointContext, asks
 * EvaluateCoatModulators for the changes there, and draws the coat with them:
 *
 *   PointContext (pressure 0.8, speed 40, ...) -> the coat's rules -> EvaluatedMods (1.2x wider,
 * ...)
 */

#include <cstdint>

#include "engine/brush/brush.hpp"

namespace Folio {

// Everything a rule can react to, at one point or stamp. One field for each ModulatorSource.
struct PointContext {
  float arcLength = 0.0f;           // mm from the start of the stroke
  float distanceRemaining = 0.0f;   // mm to its end
  float pressure = 0.0f;            // 0 to 1
  float velocity = 0.0f;            // mm/s
  float tilt = 0.0f;                // 0 upright, 1 the most
  float travelAngle = 0.0f;         // Direction of the line, radians
  float progress = 0.0f;            // 0 at the start of the stroke, 1 at its end
  float stampIndex = 0.0f;          // Which stamp this is; for a Line, which point
  float timeSeconds = 0.0f;         // The clock
  float timeSinceInput = 0.0f;      // Seconds since this point was drawn
  float timeSinceStrokeEnd = 0.0f;  // Seconds since the pen was lifted; 0 while it is down
  float baseWidth = 0.5f;           // The brush's width, mm
  float inkFlow = 1.0f;             // 1 when slow, down to 0.3 when fast
};

// What to change at that point: the coat's own settings with all its rules applied.
struct EvaluatedMods {
  float radiusScale = 1.0f;
  float lateralOffset = 0.0f;  // mm
  float worldOffsetX = 0.0f;   // mm
  float worldOffsetY = 0.0f;   // mm
  float stampLength = 1.0f;
  float hueShiftDeg = 0.0f;
  float lightnessShift = 0.0f;
  float opacityScale = 1.0f;
  float depth = 0.0f;
};

class ModulatorEvaluator {
  // The measurement a rule asks for.
  [[nodiscard]] static float GetSourceValue(ModulatorSource src, const PointContext& ctx) noexcept;

  // That measurement put through the rule's curve. x is in radians, for the waves; rawLinearArg is
  // the same in whole waves, without the phase, for the others.
  [[nodiscard]] static float EvaluateWaveform(ModulatorWaveform wf, float x, float rawLinearArg,
                                              const PointContext& ctx, uint32_t seed) noexcept;

 public:
  // Applies all of the coat's rules, in order.
  [[nodiscard]] static EvaluatedMods EvaluateCoatModulators(const BrushCoatSpec& coat,
                                                            const PointContext& ctx,
                                                            float baseWidth) noexcept;

  // The coat's colour with a hue and lightness change. outAlpha receives its opacity, 0 to 1.
  [[nodiscard]] static ColorRgba ComputeCoatColor(const BrushCoatSpec& coat, ColorRgba baseColor,
                                                  float hueShift, float lightnessShift,
                                                  float& outAlpha) noexcept;

  // Colour as hue (degrees), saturation and lightness (both 0 to 1), and back.
  static void RgbToHsl(ColorRgba rgb, float& hDeg, float& s, float& l) noexcept;
  static ColorRgba HslToRgb(float hDeg, float s, float l, uint8_t a = 255) noexcept;

  // Repeatable randomness: the same input and seed always give the same number.
  static float Noise1D(float x, uint32_t seed) noexcept;  // Smooth, -1 to 1
  static float Hash1D(uint32_t index,
                      uint32_t seed) noexcept;  // Unrelated from one to the next, 0 to 1
};

}  // namespace Folio
