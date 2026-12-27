#pragma once
/**
 * @file src/engine/brush/brush.hpp
 * @brief What a brush is: everything that decides how a stroke looks.
 *
 * A Brush is a pen (width, colour, line pattern) plus a stack of coats, painted bottom first.
 * Each coat (BrushCoatSpec) answers four questions:
 *
 *   What is laid down?   PaintMethod, BrushNib, StampShape
 *   Where?               spacing, offsets, StampDirection
 *   What changes it?     BrushModulator: "pressure makes it wider", "time fades it"
 *   Which colour?        CoatColorMode, CoatBlendMode
 *
 * Example, a blue line with a red cross-shaped stamp every two line widths:
 *
 *   Brush brush;
 *   brush.color = ColorRgba(0, 0, 255, 255);
 *   brush.AddCoat("Line");
 *   auto& crosses = brush.AddStampCoat("Crosses", 1.0f, 2.0f, 0.0f);
 *   crosses.stamps = {cross};  // see stamp_shape.hpp
 *   crosses.colorMode = CoatColorMode::FixedColor;
 *   crosses.fixedColor = ColorRgba(255, 0, 0, 255);
 *
 * This file only describes brushes. ModulatorEvaluator (brush_modulator.hpp) works out the
 * changes at each point, and CapsuleBuilder::BuildBrushInstances draws the result.
 *
 * Lengths are in mm. A name ending in Ratio or BrushSizes is in line widths instead: 0.5 on a
 * 3 mm brush is 1.5 mm. If both exist, a Ratio above 0 is used in place of the mm value for gaps
 * and lengths, and is added to it for offsets.
 */

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "core/ink_stroke_data.hpp"
#include "engine/brush/stamp_shape.hpp"

namespace Folio {

// The built-in brushes. Get one with InkEngine::GetBrushPreset, or all of them, in this order, with
// InkEngine::GetBuiltInBrushPresets.
enum class BrushPreset : uint8_t {
  StandardSolid = 0,  // The plain solid line
  Graffiti,           // A glow, a black outline and a core that changes color
  FlagBanner,         // Colored flags on a string
  HolidayLights,      // Blinking bulbs on a twisted wire
  TwistedYarn,        // Two strands woven together
  WetPaint,           // Paint that drips
  DropShadow,         // A line with a shadow
  CalligraphyChisel,  // Thick one way, thin the other
  FountainPen,        // Reacts to pressure and speed
  Highlighter,        // Wide and see-through
  Pencil,             // Grainy, and wider when tilted
  MusicStaff,         // Staff lines with notes
  SnowCloud,          // A cloud that it snows from
  JellyWobble,        // A wobbling line
  Groovy,             // Four stripes, 1970s style
  LaceRibbon,         // Four thin strands crossing
  GraphitePencil      // Shades with the side of its lead, and gets darker where it goes again
};

// -------------------------------------------------------------------------------------------------
// What a coat lays down, and where
// -------------------------------------------------------------------------------------------------

// How a coat puts its paint on the page.
enum class PaintMethod : uint8_t {
  Line = 0,    // One unbroken line along the stroke
  Stamps = 1,  // A separate mark every so often: a short line, or the coat's own `stamps`
  Lead = 2,    // The lead of a pencil, rubbed along the line. See PencilLead.
};

// Which way each stamp points.
enum class StampDirection : uint8_t {
  FollowTangent = 0,           // The way the pen was moving (music notes)
  PerpendicularAlternate = 1,  // Across the line, one side and then the other (holiday lights)
  GravityDown = 2,             // Down the page
  FixedAngle = 3,              // Down and to the right, at 45 degrees
  NormalHangDown = 4           // Across the line, on whichever side is lower (flags on a string)
};

// Where a coat takes its color from.
enum class CoatColorMode : uint8_t {
  InheritBase = 0,  // The brush's color
  FixedColor = 1,   // The coat's own fixedColor
  InvertBase = 2    // The opposite hue: blue becomes yellow
};

// How the coat's color mixes with what is already on the page.
enum class CoatBlendMode : uint8_t {
  Normal = 0,    // Covers it
  Multiply = 1,  // Darkens it, like ink over ink
  Add = 2,       // Brightens it, like light
  MaxUnion = 3   // Highlighter: crossing your own stroke does not make it darker
};

// The outline of the pen tip as it touches the paper.
enum class NibShape : uint8_t {
  Round = 0,   // The same width in every direction
  Oval = 1,    // An ellipse
  Square = 2,  // A rectangle, with corners as round as `roundness` says
  Chisel = 3,  // A slanted blade: thick one way, thin the other
};

// The tip of the pen, for coats painted as a Line.
struct BrushNib {
  NibShape shape = NibShape::Round;
  float aspectRatio = 1.0f;  // Width divided by thickness: 3 is three times as wide as thick
  float angleRad = 0.0f;     // Its slant on the page; pi/4 is 45 degrees
  bool followPath = false;   // Turn with the line instead of keeping that slant
  float roundness = 1.0f;    // Corners: 0 sharp, 1 fully round
};

// The lead of a pencil, for coats painted as a Lead.
//
// Upright, only the tip touches the paper. Leaning, the side of the lead lies on it too, from the
// tip outward to where the pen leans. So a line across that direction is wide, and one along it is
// thin. The lead leaves a little graphite as it goes, so going over it again makes it darker, also
// within one stroke.
struct PencilLead {
  float wideFromRad = 0.38f;  // Up to this lean only the tip touches; about 22 degrees
  float widestAtRad = 1.05f;  // From this lean on, all of the side does; about 60 degrees
  float sideRatio = 1.6f;     // How long that side is, in line widths
  float fade = 0.85f;         // How much lighter it is at the far end than at the tip, 0 to 1
  float darkness = 1.0f;      // How much graphite it leaves. More pressure leaves more too.
  // 0 is soft like a 6B, 0.5 an ordinary HB, 1 hard like a 6H. A soft lead crumbles: it fills the
  // holes in the paper and gets dark fast. A hard one stays light, but its line is sharper.
  float hardness = 0.5f;

  // What follows from the hardness:
  // How much graphite comes off, compared to an HB
  [[nodiscard]] float GetFlow() const { return std::exp2(1.0f - 2.0f * hardness); }
  // The darkest one stroke can get, 0 to 1, however often it goes over the same place
  [[nodiscard]] float GetDarkest() const { return 1.0f - 0.45f * hardness * hardness; }
  // How much of the paper's holes stays empty, times Brush::grain
  [[nodiscard]] float GetHoles() const { return 0.7f + 0.5f * hardness; }
  // How much of the tip fades out toward its edge, 0 to 1
  [[nodiscard]] float GetSoftEdge() const { return 1.0f - 0.6f * hardness; }
};

// -------------------------------------------------------------------------------------------------
// What changes a coat along the way
// -------------------------------------------------------------------------------------------------

// The thing that is measured at each point.
enum class ModulatorSource : uint8_t {
  ArcLength = 0,           // Distance from the start of the stroke, mm
  Pressure = 1,            // 0 to 1
  Velocity = 2,            // Pen speed, mm/s
  Tilt = 3,                // How far the pen leans: 0 upright, 1 the most
  TravelAngle = 4,         // Direction of the line, radians
  StrokeProgress = 5,      // 0 at the start of the stroke, 1 at its end
  StampIndex = 6,          // Which stamp this is: 0, 1, 2, ...
  TimeSeconds = 7,         // The clock, seconds
  TimeSinceInput = 8,      // Seconds since this point was drawn
  TimeSinceStrokeEnd = 9,  // Seconds since the pen was lifted
  DistanceRemaining = 10,  // Distance to the end of the stroke, mm
  InkFlow = 11             // 1 when the pen is slow, down to 0.3 at 1500 mm/s and above
};

// The curve that turns the measurement into a number.
enum class ModulatorWaveform : uint8_t {
  Linear = 0,              // The measurement itself, times `frequency`
  SineWave = 1,            // A smooth wave, -1 to 1
  TriangleZigzag = 2,      // A zigzag, -1 to 1
  MirrorCycle = 3,         // 0 up to 1 and back again
  AlternateSwap = 4,       // Jumps between 1 and -1
  ValueNoise1D = 5,        // Smooth and random
  HashRandom = 6,          // Random for every stamp, 0 to 1
  EaseOutClamped = 7,      // 0 to 1, fast and then slowing; takes 1 / `frequency`
  BlinkPulseClamped = 8,   // A few flashes; twinkles until the pen is lifted
  TravelingWaveJelly = 9,  // A wave that runs along the line
  SpringSettle = 10        // 0 to 1 like a weight on a spring: too far, back again, and to rest
};

// The part of the coat that changes.
enum class ModulatorTarget : uint8_t {
  RadiusScale = 0,     // Thickness, or the size of a stamp shape. Multiplies.
  LateralOffset = 1,   // Sideways from the line, mm. Adds.
  WorldOffsetX = 2,    // Across the page, mm. Adds.
  WorldOffsetY = 3,    // Down the page, mm. Adds.
  StampLength = 4,     // Length of a stamp, the way it points. Multiplies.
  HueShiftDeg = 5,     // Round the color wheel, degrees. Adds.
  LightnessShift = 6,  // -1 black, 0 no change, 1 white. Adds.
  OpacityScale = 7,    // Multiplies.
  Depth = 8            // Which stamp is on top where woven coats cross. Adds.
};

// One rule: `source` goes through `waveform` and changes `target` by
//   bias + amplitude * waveform(source * frequency)
struct BrushModulator {
  ModulatorSource source = ModulatorSource::ArcLength;
  ModulatorWaveform waveform = ModulatorWaveform::SineWave;
  ModulatorTarget target = ModulatorTarget::LateralOffset;
  float frequency = 0.5f;           // Waves per unit of the source: per mm, per second, per stamp
  float periodInBrushSizes = 0.0f;  // Above 0: the length of one wave, used instead of `frequency`
  float phase = 0.0f;               // Where in the wave to start, radians
  float amplitude = 1.0f;           // How strong, in the units of the target
  float amplitudeRatio = 0.0f;      // Not 0: used instead, and bias is then in line widths too
  float bias = 0.0f;                // The value the wave swings around
  uint32_t seed = 1337u;            // Another number gives another random pattern
};

// -------------------------------------------------------------------------------------------------
// One layer of paint
// -------------------------------------------------------------------------------------------------

// One coat: what it paints (a line or stamps), where, in which color, and the rules that change it
// along the way. A brush paints its coats in order, the first at the bottom.
struct BrushCoatSpec {
  std::string name = "Coat";
  CoatBlendMode blendMode = CoatBlendMode::Normal;
  PaintMethod paintMethod = PaintMethod::Line;

  // Size. A Line draws with the nib, a Lead with the lead; Stamps are always round-ended lines.
  BrushNib nib;
  PencilLead lead;
  float widthScale = 1.0f;  // Times the line's width

  // Stamps: how far apart, how long, and which way they point
  float stampGapMm = 4.0f;
  float stampGapRatio = 0.0f;
  float stampLengthMm = 3.5f;
  float stampLengthRatio = 0.0f;
  float radiusEndRatio = 1.0f;  // Thickness at the far end; 0.1 makes a point
  StampDirection stampDirection = StampDirection::FollowTangent;
  float stampAngleRad = 0.0f;  // Turned this much further

  // What to stamp, in turn. Empty: each stamp is one short line, sized by the settings above.
  // Shapes bring their own size, so only widthScale, the gap and the direction apply to them.
  std::vector<StampShape> stamps;
  // After the last stamp, go back to this one. Those before it are drawn only once.
  int stampRepeatFrom = 0;

  // Position, moved away from the line
  float lateralOffsetMm = 0.0f;  // Sideways
  float lateralOffsetRatio = 0.0f;
  bool alternateLateralByStamp = false;  // Every other stamp goes to the other side
  float startSkipBrushSizes = 0.0f;      // Stamps: none this close to the start
  float endSkipBrushSizes = 0.0f;        // Or to the end
  float worldOffsetX = 0.0f;             // Across the page
  float worldOffsetXRatio = 0.0f;
  float worldOffsetY = 0.0f;  // Down the page
  float worldOffsetYRatio = 0.0f;

  // Color
  CoatColorMode colorMode = CoatColorMode::InheritBase;
  ColorRgba fixedColor = ColorRgba(0, 0, 0, 255);  // For CoatColorMode::FixedColor
  float hueOffsetDeg = 0.0f;                       // Round the color wheel
  float lightnessOffset = 0.0f;                    // -1 black, 0 no change, 1 white
  float opacityScale = 1.0f;

  // Cross over and under the next coat, like two strands of yarn. Both must be Stamps with the same
  // gap. Stamps at the same place are layered by ModulatorTarget::Depth, the highest on top, and
  // both coats are painted with this one's blend mode.
  bool weaveWithNext = false;

  // The rules that change it along the way, applied in order
  std::vector<BrushModulator> modulators;

  // The functions below set something and return the coat, so calls can be chained:
  //   brush.AddCoat("Ink").SetNib(NibShape::Oval, 2.0f).BindRange(...);

  // angleRad and followPath: see BrushNib.
  BrushCoatSpec& SetNib(NibShape shape, float aspectRatio = 1.0f, float angleRad = 0.0f,
                        bool followPath = false, float roundness = 1.0f) {
    nib = {shape, std::max(aspectRatio, 0.05f), angleRad, followPath,
           std::clamp(roundness, 0.0f, 1.0f)};
    return *this;
  }

  // The simplest rule: `target` goes evenly from `from`, when the source is 0, to `to`, when it
  // reaches `fullAt`.
  //   Twice as wide at full pressure:  BindRange(Pressure, RadiusScale, 1.0f, 2.0f)
  //   Half as wide at 800 mm/s:        BindRange(Velocity, RadiusScale, 1.0f, 0.5f, 800.0f)
  BrushCoatSpec& BindRange(ModulatorSource source, ModulatorTarget target, float from, float to,
                           float fullAt = 1.0f) {
    return Bind(source, target, ModulatorWaveform::Linear, from, to - from, 1.0f / fullAt);
  }

  // Any rule. See BrushModulator.
  BrushCoatSpec& Bind(ModulatorSource src, ModulatorTarget target,
                      ModulatorWaveform waveform = ModulatorWaveform::Linear, float bias = 0.0f,
                      float amplitude = 1.0f, float frequency = 1.0f, float phase = 0.0f,
                      uint32_t seed = 1337u) {
    BrushModulator m;
    m.source = src;
    m.target = target;
    m.waveform = waveform;
    m.bias = bias;
    m.amplitude = amplitude;
    m.frequency = frequency;
    m.phase = phase;
    m.seed = seed;
    modulators.push_back(m);
    return *this;
  }

  // Adds a wave whose length is in line widths. For offsets its strength is too.
  BrushCoatSpec& BindPeriodic(ModulatorSource src, ModulatorTarget target,
                              ModulatorWaveform waveform, float periodInBrushSizes,
                              float amplitudeRatio, float bias = 0.0f, float phase = 0.0f,
                              uint32_t seed = 1337u) {
    BrushModulator m;
    m.source = src;
    m.target = target;
    m.waveform = waveform;
    m.periodInBrushSizes = periodInBrushSizes;
    m.bias = bias;
    m.phase = phase;
    m.seed = seed;
    if (target == ModulatorTarget::LateralOffset || target == ModulatorTarget::WorldOffsetX ||
        target == ModulatorTarget::WorldOffsetY) {
      m.amplitudeRatio = amplitudeRatio;
    } else {
      m.amplitude = amplitudeRatio;
    }
    modulators.push_back(m);
    return *this;
  }

  // An uneven, hand-made edge
  BrushCoatSpec& BindNoiseToWidth(float minScale = 0.85f, float maxScale = 1.15f,
                                  float frequency = 0.2f, uint32_t seed = 3u) {
    return Bind(ModulatorSource::ArcLength, ModulatorTarget::RadiusScale,
                ModulatorWaveform::ValueNoise1D, (minScale + maxScale) * 0.5f,
                (maxScale - minScale) * 0.5f, frequency, 0.0f, seed);
  }
};

// -------------------------------------------------------------------------------------------------
// The brush
// -------------------------------------------------------------------------------------------------

// Everything that decides how a stroke looks. Hand one to InkEngine::BeginStroke.
// Brush{} is a plain solid pen. The built-in brushes come from InkEngine::GetBuiltInBrushPresets().
struct Brush {
  std::string name;
  std::string description;

  // What you change all the time
  float widthMm = 2.5f;  // Before pressure, speed and tilt change it
  ColorRgba color{0x18, 0x1A, 0x20, 0xFF};
  StrokePattern pattern = StrokePattern::Solid;

  // How the pen changes the width
  bool usePressure = true;     // Only if InkingConfig allows it too
  bool useVelocity = true;     // Faster is thinner; only if the config allows it too
  bool useTilt = false;        // On if this or the config asks for it
  float speedThinning = 1.0f;  // How much of the config's thinning by speed: 0 none, 1 all of it

  // Sharp points at the ends, this many line widths long. They are the same whatever the width of
  // the brush. The end gets its point when the pen lifts.
  float startPointWidths = 0.0f;  // 0: the thin start that the config asks for
  float endPointWidths = 0.0f;    // 0: no point

  // How it is painted. A brush with no coats draws as a plain line.
  bool isAnimated = false;           // Keeps moving, so the app must keep redrawing it
  float settlingDurationSec = 0.0f;  // How long it still changes after the pen is lifted
  float opacity = 1.0f;
  float grain = 0.0f;         // Paper texture showing through: 0 none, 1 strong
  float grainScale = 2.0f;    // Size of that texture
  bool unionOverlap = false;  // Crossing your own stroke does not make it darker
  bool emitsSnow = false;     // A cloud: the app feeds it to SnowSimulation
  std::vector<BrushCoatSpec> coats;

  // Adds a coat on top and returns it. The reference is good until the next coat is added.
  BrushCoatSpec& AddCoat(std::string coatName, float widthScale = 1.0f) {
    BrushCoatSpec c;
    c.name = std::move(coatName);
    c.widthScale = widthScale;
    coats.push_back(std::move(c));
    return coats.back();
  }

  // A shifted copy of the line, for shadows. Add it before the main coat to put it underneath.
  BrushCoatSpec& AddUnderlayCoat(std::string coatName, float widthScale, float offsetXRatio = 0.0f,
                                 float offsetYRatio = 0.0f, float opacityScale = 1.0f,
                                 float lightnessOffset = 0.0f) {
    BrushCoatSpec c;
    c.name = std::move(coatName);
    c.widthScale = widthScale;
    c.worldOffsetXRatio = offsetXRatio;
    c.worldOffsetYRatio = offsetYRatio;
    c.opacityScale = opacityScale;
    c.lightnessOffset = lightnessOffset;
    coats.push_back(std::move(c));
    return coats.back();
  }

  // Separate marks along the line; gap and length are in line widths.
  BrushCoatSpec& AddStampCoat(std::string coatName, float widthScale, float gapRatio,
                              float lengthRatio,
                              StampDirection orientation = StampDirection::FollowTangent) {
    BrushCoatSpec c;
    c.name = std::move(coatName);
    c.paintMethod = PaintMethod::Stamps;
    c.widthScale = widthScale;
    c.stampGapRatio = gapRatio;
    c.stampLengthRatio = lengthRatio;
    c.stampDirection = orientation;
    coats.push_back(std::move(c));
    return coats.back();
  }
};

}  // namespace Folio
