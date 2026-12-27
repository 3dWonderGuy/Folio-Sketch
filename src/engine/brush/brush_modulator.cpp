/**
 * @file src/engine/brush/brush_modulator.cpp
 * @brief Works out what a coat's rules do at one point of a stroke.
 *
 * EvaluateCoatModulators runs this for every point, or every stamp, of every coat. Per rule:
 *
 *   1. GetSourceValue    read the measurement the rule asks for      pressure = 0.8
 *   2. EvaluateWaveform  put it through the rule's curve             0.8 (a straight line)
 *   3. bias + amplitude * that                                       0.5 + 0.7 * 0.8 = 1.06
 *   4. apply it to the rule's target                                 6% wider
 *
 * The rest of the file is what these need: colour conversion and repeatable random numbers.
 */

#include "engine/brush/brush_modulator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace Folio {

namespace {
constexpr float kPi = std::numbers::pi_v<float>;
constexpr float kTwoPi = 2.0f * kPi;

// 0 to 1, fast at first and then slowing down. Stays at 1 after that.
float EaseOut(float t) {
  const float left = 1.0f - std::clamp(t, 0.0f, 1.0f);
  return 1.0f - left * left * left;
}

// How far into its current wave x is: 0 at the start, almost 1 at the end. x is in radians.
float PartOfWave(float x) {
  const float part = std::fmod(x / kTwoPi, 1.0f);
  return part < 0.0f ? part + 1.0f : part;
}
}  // namespace

// -------------------------------------------------------------------------------------------------
// The rules
// -------------------------------------------------------------------------------------------------

// All the rules of one coat at one point. Called for every point of every frame, so it allocates
// nothing.
EvaluatedMods ModulatorEvaluator::EvaluateCoatModulators(const BrushCoatSpec& coat,
                                                         const PointContext& ctx) noexcept {
  // Start from the coat's own settings
  EvaluatedMods res;
  res.lateralOffset = coat.lateralOffsetMm + coat.lateralOffsetRatio * ctx.baseWidth;
  // Every other stamp goes to the other side
  if (coat.alternateLateralByStamp && static_cast<uint32_t>(ctx.stampIndex) % 2 != 0) {
    res.lateralOffset = -res.lateralOffset;
  }
  res.worldOffsetX = coat.worldOffsetX + coat.worldOffsetXRatio * ctx.baseWidth;
  res.worldOffsetY = coat.worldOffsetY + coat.worldOffsetYRatio * ctx.baseWidth;
  res.hueShiftDeg = coat.hueOffsetDeg;
  res.lightnessShift = coat.lightnessOffset;
  res.opacityScale = coat.opacityScale;

  // Then apply the rules, one after the other
  for (const BrushModulator& mod : coat.modulators) {
    // Waves per unit of the source; a period in line widths is turned into that
    const float frequency = mod.periodInBrushSizes > 0.0f
                                ? 1.0f / (mod.periodInBrushSizes * std::max(ctx.baseWidth, 0.1f))
                                : mod.frequency;
    // How many waves in we are, and the same as an angle
    const float waves = frequency * GetSourceValue(mod.source, ctx);
    const float wave =
        EvaluateWaveform(mod.waveform, waves * kTwoPi + mod.phase, waves, ctx, mod.seed);

    // With an amplitudeRatio, strength and bias are in line widths
    const bool inLineWidths = mod.amplitudeRatio != 0.0f;
    const float amplitude = inLineWidths ? mod.amplitudeRatio * ctx.baseWidth : mod.amplitude;
    const float bias = inLineWidths ? mod.bias * ctx.baseWidth : mod.bias;
    const float value = bias + amplitude * wave;

    // Scales multiply, offsets and shifts add. The limits keep a rule from producing a size below
    // zero, or a color that does not exist.
    switch (mod.target) {
      case ModulatorTarget::RadiusScale:
        res.radiusScale = std::max(0.01f, res.radiusScale * value);
        break;
      case ModulatorTarget::LateralOffset:
        res.lateralOffset += value;
        break;
      case ModulatorTarget::WorldOffsetX:
        res.worldOffsetX += value;
        break;
      case ModulatorTarget::WorldOffsetY:
        res.worldOffsetY += value;
        break;
      case ModulatorTarget::StampLength:
        res.stampLength = std::max(0.05f, res.stampLength * value);
        break;
      case ModulatorTarget::HueShiftDeg:
        res.hueShiftDeg += value;
        break;
      case ModulatorTarget::LightnessShift:
        res.lightnessShift = std::clamp(res.lightnessShift + value, -1.0f, 1.0f);
        break;
      case ModulatorTarget::OpacityScale:
        res.opacityScale = std::clamp(res.opacityScale * value, 0.0f, 1.0f);
        break;
      case ModulatorTarget::Depth:
        res.depth += value;
        break;
    }
  }
  return res;
}

// Step 1: picks the measurement out of the context.
float ModulatorEvaluator::GetSourceValue(ModulatorSource src, const PointContext& ctx) noexcept {
  // clang-format off
  switch (src) {
    case ModulatorSource::ArcLength:          return ctx.arcLength;
    case ModulatorSource::Pressure:           return ctx.pressure;
    case ModulatorSource::Velocity:           return ctx.velocity;
    case ModulatorSource::Tilt:               return ctx.tilt;
    case ModulatorSource::TravelAngle:        return ctx.travelAngle;
    case ModulatorSource::StrokeProgress:     return ctx.progress;
    case ModulatorSource::StampIndex:         return ctx.stampIndex;
    case ModulatorSource::TimeSeconds:        return ctx.timeSeconds;
    case ModulatorSource::TimeSinceInput:     return ctx.timeSinceInput;
    case ModulatorSource::TimeSinceStrokeEnd: return ctx.timeSinceStrokeEnd;
    case ModulatorSource::DistanceRemaining:  return ctx.distanceRemaining;
    case ModulatorSource::InkFlow:            return ctx.inkFlow;
  }
  // clang-format on
  return 0.0f;
}

// Step 2: the curve. Each case says what shape it has; the ranges are listed at ModulatorWaveform.
float ModulatorEvaluator::EvaluateWaveform(ModulatorWaveform wf, float angle, float waves,
                                           const PointContext& ctx, uint32_t seed) noexcept {
  switch (wf) {
    case ModulatorWaveform::Linear:
      return waves;

    case ModulatorWaveform::SineWave:
      return std::sin(angle);

    case ModulatorWaveform::TriangleZigzag: {
      // Up from -1 to 1 in the first half, back down in the second
      const float part = PartOfWave(angle);
      return part < 0.5f ? 4.0f * part - 1.0f : 3.0f - 4.0f * part;
    }

    case ModulatorWaveform::MirrorCycle: {
      // Up from 0 to 1 over one wave, back down over the next
      float part = std::fmod(angle / kTwoPi, 2.0f);
      if (part < 0.0f) part += 2.0f;
      return part <= 1.0f ? part : 2.0f - part;
    }

    case ModulatorWaveform::AlternateSwap:
      return PartOfWave(angle) < 0.5f ? 1.0f : -1.0f;

    case ModulatorWaveform::ValueNoise1D:
      return Noise1D(angle / kTwoPi, seed);

    case ModulatorWaveform::HashRandom:
      // A new number every hundredth of a wave
      return Hash1D(static_cast<uint32_t>(std::abs(waves * 100.0f)), seed);

    case ModulatorWaveform::EaseOutClamped:
      return EaseOut(waves);

    case ModulatorWaveform::SpringSettle: {
      // A weight let go on a spring. After one wave it is nearly at rest.
      constexpr float kDamping = 4.0f;         // How soon the swinging dies out
      constexpr float kSwing = kTwoPi * 1.6f;  // How often it swings: 1.6 times in one wave
      if (waves <= 0.0f) return 0.0f;
      const float swing = kSwing * waves;
      return 1.0f -
             std::exp(-kDamping * waves) * (std::cos(swing) + kDamping / kSwing * std::sin(swing));
    }

    case ModulatorWaveform::BlinkPulseClamped: {
      // During the first wave: a flash, dark, and a second flash
      if (waves >= 0.0f && waves < 1.0f) return std::max(0.0f, std::sin(waves * kPi * 3.0f));
      // The pen is up: off
      if (ctx.timeSinceStrokeEnd > 0.0f) return 0.0f;
      // Still drawing: twinkle, each stamp a little after the one before
      const float twinkle = std::sin(ctx.timeSinceInput * 5.0f + ctx.stampIndex * 2.1f);
      return twinkle > 0.25f ? 0.85f : 0.0f;
    }

    case ModulatorWaveform::TravelingWaveJelly: {
      constexpr float kWaveBrushSizes = 3.8f;  // Length of one wave, in line widths
      constexpr float kWavesPerSec = 2.0f;     // How fast they move along the line
      constexpr float kSettleSec = 0.90f;      // They come to rest this long after the pen lifts

      // The time the waves have been moving
      float movingSec = ctx.timeSinceInput;
      if (ctx.timeSinceStrokeEnd > 0.0f) {
        // Up to pen-up in full, then slower and slower until they stand still
        const float untilPenUp = std::max(0.0f, ctx.timeSinceInput - ctx.timeSinceStrokeEnd);
        movingSec = untilPenUp + EaseOut(ctx.timeSinceStrokeEnd / kSettleSec) * kSettleSec;
      }
      const float along = ctx.arcLength / (std::max(ctx.baseWidth, 1.0f) * kWaveBrushSizes);
      return std::sin((along - movingSec * kWavesPerSec) * kTwoPi);
    }
  }
  return 0.0f;
}

// -------------------------------------------------------------------------------------------------
// Color
// -------------------------------------------------------------------------------------------------

// Hue and lightness cannot be changed in red, green and blue directly, so the color goes to HSL and
// back.
ColorRgba ModulatorEvaluator::ComputeCoatColor(const BrushCoatSpec& coat, ColorRgba baseColor,
                                               float hueShift, float lightnessShift,
                                               float& outAlpha) noexcept {
  ColorRgba color = coat.colorMode == CoatColorMode::FixedColor ? coat.fixedColor : baseColor;
  // The opposite hue is half way round the color wheel
  if (coat.colorMode == CoatColorMode::InvertBase) hueShift += 180.0f;

  // Skip the conversion if nothing changes: this runs for every point
  if (std::abs(hueShift) > 0.1f || std::abs(lightnessShift) > 0.01f) {
    float hue = 0.0f, saturation = 0.0f, lightness = 0.0f;
    RgbToHsl(color, hue, saturation, lightness);
    color = HslToRgb(hue + hueShift, saturation, lightness + lightnessShift, color.a);
  }

  outAlpha = static_cast<float>(color.a) / 255.0f;
  return color;
}

// Hue is an angle on the color wheel: 0 red, 120 green, 240 blue.
void ModulatorEvaluator::RgbToHsl(ColorRgba rgb, float& hDeg, float& s, float& l) noexcept {
  const float r = static_cast<float>(rgb.r) / 255.0f;
  const float g = static_cast<float>(rgb.g) / 255.0f;
  const float b = static_cast<float>(rgb.b) / 255.0f;

  const float maxVal = std::max({r, g, b});
  const float minVal = std::min({r, g, b});
  const float delta = maxVal - minVal;

  l = (maxVal + minVal) * 0.5f;

  // All three the same: a grey, which has no hue
  if (delta < 1e-5f) {
    hDeg = 0.0f;
    s = 0.0f;
    return;
  }

  s = l > 0.5f ? delta / (2.0f - maxVal - minVal) : delta / (maxVal + minVal);

  // The strongest color gives the third of the wheel, the other two the place within it
  if (maxVal == r) {
    hDeg = 60.0f * std::fmod((g - b) / delta, 6.0f);
  } else if (maxVal == g) {
    hDeg = 60.0f * ((b - r) / delta + 2.0f);
  } else {
    hDeg = 60.0f * ((r - g) / delta + 4.0f);
  }
  if (hDeg < 0.0f) hDeg += 360.0f;
}

// The way back. s and l outside 0 to 1 are clamped, so a rule cannot produce an impossible color.
ColorRgba ModulatorEvaluator::HslToRgb(float hDeg, float s, float l, uint8_t a) noexcept {
  // Any angle is allowed: bring it back to 0 to 360
  hDeg = std::fmod(hDeg, 360.0f);
  if (hDeg < 0.0f) hDeg += 360.0f;
  s = std::clamp(s, 0.0f, 1.0f);
  l = std::clamp(l, 0.0f, 1.0f);

  const float c = (1.0f - std::abs(2.0f * l - 1.0f)) * s;  // The strongest color
  const float x = c * (1.0f - std::abs(std::fmod(hDeg / 60.0f, 2.0f) - 1.0f));  // The second
  const float m = l - c * 0.5f;  // Added to all three to reach the lightness

  // The wheel has six parts, each with its own strongest and second color
  float r = 0.0f, g = 0.0f, b = 0.0f;
  if (hDeg < 60.0f) {
    r = c, g = x;
  } else if (hDeg < 120.0f) {
    r = x, g = c;
  } else if (hDeg < 180.0f) {
    g = c, b = x;
  } else if (hDeg < 240.0f) {
    g = x, b = c;
  } else if (hDeg < 300.0f) {
    r = x, b = c;
  } else {
    r = c, b = x;
  }

  const auto toByte = [m](float v) {
    return static_cast<uint8_t>(std::clamp((v + m) * 255.0f, 0.0f, 255.0f));
  };
  return ColorRgba(toByte(r), toByte(g), toByte(b), a);
}

// -------------------------------------------------------------------------------------------------
// Repeatable randomness
//
// A stroke is drawn again every frame, so its "random" parts must come out the same each time.
// -------------------------------------------------------------------------------------------------

// Each whole number gets its own random value: used for single stamps, such as pencil specks.
float ModulatorEvaluator::Hash1D(uint32_t index, uint32_t seed) noexcept {
  // Scramble the bits, with constants from MurmurHash3, so that neighbours come out unrelated
  uint32_t h = index * 0x85ebca6bu ^ seed;
  h = (h ^ (h >> 13)) * 0xc2b2ae35u;
  h ^= h >> 16;
  // Keep 24 bits, which a float holds exactly, and scale them to 0 to 1
  return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x00FFFFFFu);
}

// Values close together give results close together: used for uneven edges.
float ModulatorEvaluator::Noise1D(float x, uint32_t seed) noexcept {
  // A random value at every whole number, and a smooth curve from one to the next
  const int i = static_cast<int>(std::floor(x));
  const float f = x - static_cast<float>(i);
  const float u = f * f * (3.0f - 2.0f * f);

  const float before = Hash1D(static_cast<uint32_t>(i), seed) * 2.0f - 1.0f;
  const float after = Hash1D(static_cast<uint32_t>(i + 1), seed) * 2.0f - 1.0f;
  return (1.0f - u) * before + u * after;
}

}  // namespace Folio
