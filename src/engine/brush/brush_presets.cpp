/**
 * @file src/engine/brush/brush_presets.cpp
 * @brief The brushes that come with the library, one function each.
 *
 * To add one: write a function here, give it a name in BrushPreset (brush.hpp), and add it to the
 * switch in BuiltInBrush at the bottom.
 *
 * Presets marked "Google Cahier" were inspired by and rebuilt from the brushes in Google's
 * Cahier app (https://github.com/android/cahier), Apache License 2.0, and modified for
 * this engine. See NOTICE.
 */

#include "engine/brush/brush_presets.hpp"

#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace Folio {

namespace {
constexpr float kPi = std::numbers::pi_v<float>;

// A built-in brush keeps one width however fast the pen moves, unless it says otherwise
Brush NewPreset() {
  Brush brush;
  brush.useVelocity = false;
  return brush;
}

// -------------------------------------------------------------------------------------------------
// Music, as stamp shapes. The staff lines are 0.35 line widths apart, so moving one
// step up in pitch is half of that. y points down, so higher notes have a smaller y.
// -------------------------------------------------------------------------------------------------
constexpr float kStaffGap = 0.35f;
constexpr float kThin = 0.022f;  // Bar lines, and the short lines above the staff

// Two small helpers, so the drawings below read as lists of lines and dots.
StampPath Line(float x0, float y0, float x1, float y1, float radius) {
  return {{{x0, y0, radius}, {x1, y1, radius}}};
}
StampPath Dot(float x, float y, float radius) { return {{{x, y, radius}}}; }

// Curls round the second line from the bottom, which is the note G
StampShape TrebleClef() {
  const StampPath curl{{{0.00f, 0.33f, 0.022f},
                        {0.13f, 0.44f, 0.035f},
                        {0.03f, 0.60f, 0.050f},
                        {-0.19f, 0.55f, 0.060f},
                        {-0.28f, 0.30f, 0.060f},
                        {-0.16f, 0.02f, 0.045f},
                        {0.06f, -0.25f, 0.030f},
                        {0.19f, -0.55f, 0.030f},
                        {0.18f, -0.88f, 0.040f},
                        {0.08f, -1.05f, 0.028f},
                        {-0.02f, -0.88f, 0.030f},
                        {-0.02f, -0.55f, 0.045f},
                        {0.06f, -0.05f, 0.042f},
                        {0.13f, 0.45f, 0.038f},
                        {0.17f, 0.82f, 0.032f},
                        {0.07f, 1.02f, 0.028f},
                        {-0.09f, 0.97f, 0.030f}},
                       /*curved=*/true};
  return {{curl, Dot(-0.0725f, 0.90f, 0.085f)}};
}

// How long a note lasts, which decides how it is drawn: ring or filled, stem, dot, flag.
enum class NoteLength { Eighth, Quarter, DottedQuarter, Half, Whole };
// One note of the tune.
struct Note {
  int step;  // Pitch, in steps above the middle line
  NoteLength length;
  bool barBefore = false;
};

// The tune that Music Staff writes, one stamp per note.
constexpr Note kJingleBells[] = {
    {3, NoteLength::Quarter},       {3, NoteLength::Quarter},    {3, NoteLength::Half},
    {3, NoteLength::Quarter, true}, {3, NoteLength::Quarter},    {3, NoteLength::Half},
    {3, NoteLength::Quarter, true}, {5, NoteLength::Quarter},    {1, NoteLength::DottedQuarter},
    {2, NoteLength::Eighth},        {3, NoteLength::Whole, true}};

// Draws one note, part by part: bar line, extra lines, head, dot, stem, flag.
StampShape NoteShape(const Note& note) {
  StampShape shape;
  const float y = -0.5f * kStaffGap * static_cast<float>(note.step);

  // The bar line in front of it
  if (note.barBefore)
    shape.paths.push_back(Line(-0.62f, -2.0f * kStaffGap, -0.62f, 2.0f * kStaffGap, kThin));
  // Short extra lines for a note above the staff
  for (float lineY = -3.0f * kStaffGap; lineY >= y - 0.01f; lineY -= kStaffGap) {
    shape.paths.push_back(Line(-0.30f, lineY, 0.30f, lineY, kThin));
  }

  // The head: a slanted ring for long notes, filled for short ones
  if (note.length == NoteLength::Half || note.length == NoteLength::Whole) {
    constexpr int kSides = 20;
    const float halfWidth = note.length == NoteLength::Whole ? 0.21f : 0.17f;
    StampPath ring;
    for (int i = 0; i <= kSides; ++i) {
      const float angle = 6.2831853f * static_cast<float>(i) / kSides;
      const float ringX = halfWidth * std::cos(angle), ringY = 0.115f * std::sin(angle);
      // Turned 20 degrees: 0.94 and 0.34 are its cosine and sine
      ring.points.push_back(
          {0.94f * ringX - 0.34f * ringY, y - 0.34f * ringX - 0.94f * ringY, 0.038f});
    }
    shape.paths.push_back(std::move(ring));
  } else {
    shape.paths.push_back(Line(-0.05f, y + 0.022f, 0.05f, y - 0.022f, 0.14f));
  }
  if (note.length == NoteLength::DottedQuarter)
    shape.paths.push_back(Dot(0.3205f, y - 0.09f, 0.05f));
  if (note.length == NoteLength::Whole) return shape;  // no stem

  // The stem points back into the staff: down from a high note, up from a low one
  const float down = y < 0.0f ? 1.0f : -1.0f;
  const float stemX = -0.155f * down;
  const float stemEnd = y + 1.05f * down;
  shape.paths.push_back(Line(stemX, y, stemX, stemEnd, 0.028f));
  if (note.length == NoteLength::Eighth) {
    shape.paths.push_back({{{stemX, stemEnd, 0.035f},
                            {stemX + 0.08f, stemEnd - 0.22f * down, 0.050f},
                            {stemX + 0.24f, stemEnd - 0.40f * down, 0.038f},
                            {stemX + 0.20f, stemEnd - 0.68f * down, 0.012f}},
                           /*curved=*/true});
  }
  return shape;
}

// -------------------------------------------------------------------------------------------------
// The brushes
// -------------------------------------------------------------------------------------------------

// One plain round coat. Also what an unknown preset falls back to.
Brush MakeStandardSolid() {
  Brush brush = NewPreset();
  brush.name = "Standard Solid";
  brush.description = "A plain, smooth line.";
  brush.AddCoat("Solid Core", 1.0f);
  return brush;
}

// A glow of the pen's color, a black outline, and a core whose hue drifts back and forth.
// Google Cahier: graffiti
Brush MakeGraffiti() {
  Brush brush = NewPreset();
  brush.name = "Graffiti Spray";
  brush.description =
      "Base-color halo, thick black outline and a core whose hue shifts smoothly along the stroke.";

  brush.AddCoat("Outer Halo", 1.30f).BindNoiseToWidth(0.95f, 1.05f, 0.2f, 3u);

  auto& outline = brush.AddCoat("Black Outline", 1.05f);
  outline.colorMode = CoatColorMode::FixedColor;
  outline.fixedColor = ColorRgba(12, 12, 16, 255);
  outline.BindNoiseToWidth(0.95f, 1.10f, 0.2f, 3u);

  brush.AddCoat("Hue-Shifting Core", 0.55f)
      .BindNoiseToWidth(0.8f, 1.2f, 0.2f, 3u)
      .BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::HueShiftDeg,
                    ModulatorWaveform::MirrorCycle, 10.0f, 115.0f);
  return brush;
}

// Triangles hanging from a string, each a sixth of the color wheel further than the last.
// Google Cahier: flag_banner
Brush MakeFlagBanner() {
  Brush brush = NewPreset();
  brush.name = "Flag Banner";
  brush.description =
      "Rainbow triangular flags whose flat top sits on the string and hang downward.";

  auto& flags =
      brush.AddStampCoat("Pennant Flags", 1.0f, 1.20f, 0.0f, StampDirection::NormalHangDown);
  flags.stamps = {StampShape::Triangle(0.95f, 1.25f)};
  flags.startSkipBrushSizes = 0.7f;
  flags.endSkipBrushSizes = 0.7f;
  flags.Bind(ModulatorSource::StampIndex, ModulatorTarget::HueShiftDeg, ModulatorWaveform::Linear,
             0.0f, 60.0f, 1.0f);

  auto& str = brush.AddCoat("String", 0.10f);
  str.colorMode = CoatColorMode::FixedColor;
  str.fixedColor = ColorRgba(15, 15, 18, 255);
  return brush;
}

// Two wires twisted together, with sockets and bulbs on alternating sides.
// Google Cahier: holiday_lights
Brush MakeHolidayLights() {
  Brush brush = NewPreset();
  brush.name = "Holiday Lights";
  brush.description = "Twisted wires with sockets and bulbs that blink live while drawing.";
  brush.isAnimated = true;
  brush.settlingDurationSec = 0.65f;

  for (int w = 0; w < 2; ++w) {
    auto& wire = brush.AddCoat((w == 0) ? "Twisted Wire A" : "Twisted Wire B", 0.12f);
    wire.colorMode = CoatColorMode::FixedColor;
    wire.fixedColor = (w == 0) ? ColorRgba(35, 45, 38, 255) : ColorRgba(25, 35, 28, 255);
    wire.BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::LateralOffset,
                      ModulatorWaveform::SineWave, 5.0f, 0.25f, 0.0f, (w == 0) ? 0.0f : kPi);
  }

  auto& sockets = brush.AddStampCoat("Bulb Sockets", 0.32f, 2.0f, 0.40f,
                                     StampDirection::PerpendicularAlternate);
  sockets.startSkipBrushSizes = 1.0f;
  sockets.lateralOffsetRatio = 0.20f;
  sockets.alternateLateralByStamp = true;
  sockets.radiusEndRatio = 0.90f;
  sockets.colorMode = CoatColorMode::FixedColor;
  sockets.fixedColor = ColorRgba(20, 28, 22, 255);

  auto& bulbs = brush.AddStampCoat("Glowing Bulbs", 0.40f, 2.0f, 0.80f,
                                   StampDirection::PerpendicularAlternate);
  bulbs.startSkipBrushSizes = 1.0f;
  bulbs.lateralOffsetRatio = 0.45f;
  bulbs.alternateLateralByStamp = true;
  bulbs.radiusEndRatio = 0.65f;
  bulbs
      .Bind(ModulatorSource::StampIndex, ModulatorTarget::HueShiftDeg, ModulatorWaveform::Linear,
            0.0f, 360.0f, 0.20f)
      .Bind(ModulatorSource::TimeSinceInput, ModulatorTarget::LightnessShift,
            ModulatorWaveform::BlinkPulseClamped, 0.10f, 0.42f,
            1.666f);  // the first flashes take 0.6 s
  return brush;
}

// Two rows of dots that sway in opposite directions and cross over and under each other.
// Google Cahier: twisted_yarn
Brush MakeTwistedYarn() {
  Brush brush = NewPreset();
  brush.name = "Twisted Yarn";
  brush.description =
      "Two solid-color strands built from stacked round bumps that weave over and under each "
      "other.";

  constexpr float kTwist = 3.0f;  // Length of one full twist, in line widths
  for (const bool second : {false, true}) {
    auto& strand = brush.AddStampCoat(second ? "Strand 2" : "Strand 1", 0.55f, 0.40f, 0.0f);
    strand.stamps = {StampShape::Dot()};
    strand.weaveWithNext = !second;
    strand.hueOffsetDeg = second ? 180.0f : 0.0f;  // the opposite color

    // Sways from side to side; the second strand is half a twist behind the first
    const float phase = second ? kPi : 0.0f;
    strand.BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::LateralOffset,
                        ModulatorWaveform::SineWave, kTwist, 0.38f, 0.0f, phase);
    // On top while it sways one way, underneath and a little darker on the way back
    strand.BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::Depth,
                        ModulatorWaveform::SineWave, kTwist, 1.0f, 0.0f, phase - 0.5f * kPi);
    strand.BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::LightnessShift,
                        ModulatorWaveform::AlternateSwap, kTwist, -0.05f, -0.05f,
                        phase + 0.5f * kPi);
    // Bumps: lighter and darker in turn (the small phase keeps it off the edge), not all one size
    strand.Bind(ModulatorSource::StampIndex, ModulatorTarget::LightnessShift,
                ModulatorWaveform::AlternateSwap, 0.01f, -0.04f, 0.5f, 0.1f);
    strand.Bind(ModulatorSource::StampIndex, ModulatorTarget::RadiusScale,
                ModulatorWaveform::HashRandom, 0.88f, 0.24f, 1.0f, 0.0f, second ? 78u : 77u);
  }
  return brush;
}

// Drops that run down from the lower edge, bounce and come to rest, behind a line of paint with a
// shine on it. Everything has a darker rim, which makes it look round.
// Google Cahier: wet_paint
Brush MakeWetPaint() {
  Brush brush = NewPreset();
  brush.name = "Wet Paint (Gravity Drips)";
  brush.description =
      "Wet paint that runs: drops form on the lower edge, longer where the pen moved slowly, and "
      "wobble before they come to rest.";
  brush.isAnimated = true;
  brush.settlingDurationSec = 3.2f;  // The big drops need 2 seconds for one wave, and then some

  // A hanging drop: a wide top that melts into the line, a thin neck, and a heavy round end
  const StampShape rim{{{{{0.0f, 0.0f, 0.62f},
                          {0.12f, 0.0f, 0.34f},
                          {0.35f, 0.0f, 0.20f},
                          {0.72f, 0.0f, 0.18f},
                          {1.0f, 0.0f, 0.42f}}}}};
  // The same, a little smaller, so that the rim shows around it
  const StampShape paint{{{{{0.0f, 0.03f, 0.50f},
                            {0.12f, 0.03f, 0.25f},
                            {0.35f, 0.03f, 0.13f},
                            {0.72f, 0.03f, 0.12f},
                            {0.985f, 0.05f, 0.31f}}}}};
  // A shine on the left of the round end
  const StampShape glint{{{{{0.93f, 0.17f, 0.075f}, {0.99f, 0.18f, 0.06f}}}}};

  struct Part {
    const char* name;
    const StampShape& shape;
    float lightness;
  };
  const Part parts[] = {
      {"Drop Rims", rim, -0.09f}, {"Drops", paint, 0.0f}, {"Drop Shines", glint, 0.42f}};

  // Small quick drops, and big slow ones in front of them
  for (const bool big : {false, true}) {
    const uint32_t seed = big ? 37u : 71u;
    const float longest = big ? 17.0f : 15.0f;  // In drop widths, before chance shortens it
    const float runSec = big ? 2.0f : 1.1f;

    // All three parts use the same rules and seeds, so they stay together
    for (const Part& part : parts) {
      auto& drops = brush.AddStampCoat((big ? "Big " : "Small ") + std::string(part.name),
                                       big ? 0.46f : 0.26f, big ? 1.15f : 0.55f, 0.0f,
                                       StampDirection::GravityDown);
      drops.stamps = {part.shape};
      drops.lightnessOffset = part.lightness;
      drops.worldOffsetYRatio = 0.10f;
      drops.startSkipBrushSizes = 0.3f;
      drops.endSkipBrushSizes = 0.3f;

      // Not evenly spaced, and not all as thick
      drops.BindPeriodic(ModulatorSource::StampIndex, ModulatorTarget::WorldOffsetX,
                         ModulatorWaveform::HashRandom, 1.0f, 0.5f, -0.25f, 0.0f, seed + 16u);
      drops.Bind(ModulatorSource::StampIndex, ModulatorTarget::RadiusScale,
                 ModulatorWaveform::HashRandom, 0.7f, 0.5f, 1.0f, 0.0f, seed + 4u);

      // Length: a few long, many too short to show under the paint. Two rules with the same
      // random number multiply, which makes long ones rarer.
      drops.Bind(ModulatorSource::StampIndex, ModulatorTarget::StampLength,
                 ModulatorWaveform::HashRandom, -0.3f * longest, longest, 1.0f, 0.0f, seed);
      drops.Bind(ModulatorSource::StampIndex, ModulatorTarget::StampLength,
                 ModulatorWaveform::HashRandom, 0.0f, 1.0f, 1.0f, 0.0f, seed);

      // Paint pools where the pen is slow; above 250 mm/s nothing runs
      drops.Bind(ModulatorSource::Velocity, ModulatorTarget::StampLength, ModulatorWaveform::Linear,
                 1.15f, -1.0f, 1.0f / 220.0f);

      // Runs down, a little too far, and bounces to rest
      drops.Bind(ModulatorSource::TimeSinceInput, ModulatorTarget::StampLength,
                 ModulatorWaveform::SpringSettle, 0.0f, 1.0f, 1.0f / runSec);
    }
  }

  // The line: its rim, and the paint a little higher so that the rim shows below. Both have the
  // same uneven edge, and wobble softly until the pen has been up for a moment.
  for (const bool isRim : {true, false}) {
    auto& line = brush.AddCoat(isRim ? "Rim" : "Paint", isRim ? 1.0f : 0.84f);
    line.lightnessOffset = isRim ? -0.09f : 0.0f;
    line.worldOffsetYRatio = isRim ? 0.0f : -0.045f;
    line.BindNoiseToWidth(0.90f, 1.14f, 0.22f, 9u);
    line.Bind(ModulatorSource::ArcLength, ModulatorTarget::RadiusScale,
              ModulatorWaveform::TravelingWaveJelly, 1.0f, 0.07f);
  }

  auto& shine = brush.AddCoat("Wet Shine", 0.11f);
  shine.lightnessOffset = 0.38f;
  shine.BindNoiseToWidth(-0.7f, 1.6f, 0.11f, 21u);  // broken into glints
  shine.worldOffsetYRatio = -0.24f;
  return brush;
}

// A darker copy of the line, moved down and to the right, under the line itself.
// Google Cahier: shadow
Brush MakeDropShadow() {
  Brush brush = NewPreset();
  brush.name = "3D Drop Shadow";
  brush.description = "Offset darkened copy of the base color beneath the stroke.";

  brush.AddUnderlayCoat("Cast Shadow", 1.05f, 0.45f, 0.65f, 0.65f, -0.22f);

  brush.AddCoat("Foreground Stroke", 1.0f);
  return brush;
}

// A flat nib held at 45 degrees.
// Google Cahier: calligraphy
Brush MakeCalligraphyChisel() {
  Brush brush = NewPreset();
  brush.name = "Calligraphy Chisel";
  brush.description =
      "Broad-edge nib held at 45 degrees: thick going down-right, thin going up-right.";
  brush.unionOverlap = true;

  brush.AddCoat("Chisel Nib", 1.2f).SetNib(NibShape::Chisel, 3.5f, -0.25f * kPi);
  return brush;
}

// Thicker when pressed, thinner when fast, because less ink reaches the paper.
Brush MakeFountainPen() {
  Brush brush = NewPreset();
  brush.name = "Fountain Pen";
  brush.description = "Pressure and speed sensitive line: thick when slow, thin when fast.";
  brush.usePressure = true;
  brush.useVelocity = true;
  brush.AddCoat("Nib", 0.80f)
      .BindRange(ModulatorSource::Pressure, ModulatorTarget::RadiusScale, 0.3f, 1.4f)
      .BindRange(ModulatorSource::InkFlow, ModulatorTarget::RadiusScale, 0.35f, 1.0f);
  return brush;
}

// A wide see-through line that does not darken where it crosses itself.
Brush MakeHighlighter() {
  Brush brush = NewPreset();
  brush.name = "Highlighter";
  brush.description =
      "Wide translucent stroke; overlaps never darken (set-union), joins are seamless.";
  brush.usePressure = false;
  brush.opacity = 0.38f;
  brush.unionOverlap = true;
  auto& highlight = brush.AddCoat("Highlight", 1.9f);
  highlight.blendMode = CoatBlendMode::MaxUnion;
  return brush;
}

// A grainy body with loose specks around it. Pressure makes it darker, tilt makes it wider.
// Google Cahier: shading_pencil
Brush MakePencil() {
  Brush brush = NewPreset();
  brush.name = "Shading Pencil";
  brush.description =
      "Paper-grain graphite; light pressure is faint, tilt widens it to shade, specks add texture.";
  brush.usePressure = false;
  brush.useTilt = true;
  brush.unionOverlap = true;
  brush.grain = 0.85f;
  brush.grainScale = 2.4f;

  auto& body = brush.AddCoat("Graphite Body", 0.55f);
  body.blendMode = CoatBlendMode::MaxUnion;
  // useTilt widens it, so there is no rule for tilt here
  body.BindRange(ModulatorSource::Pressure, ModulatorTarget::OpacityScale, 0.12f, 1.0f);

  auto& specks = brush.AddStampCoat("Graphite Specks", 0.10f, 0.22f, 0.0f);
  specks.stampLengthMm = 0.1f;
  specks.opacityScale = 0.55f;

  // Scattered up to half a line width to either side, in different sizes
  BrushModulator scatter;
  scatter.source = ModulatorSource::StampIndex;
  scatter.waveform = ModulatorWaveform::HashRandom;
  scatter.target = ModulatorTarget::LateralOffset;
  scatter.amplitudeRatio = 0.9f;
  scatter.bias = -0.5f;
  scatter.seed = 31u;
  specks.modulators.push_back(scatter);

  specks.Bind(ModulatorSource::StampIndex, ModulatorTarget::RadiusScale,
              ModulatorWaveform::HashRandom, 0.4f, 1.2f, 0.5f, 0.0f, 57u);
  return brush;
}

// Upright it writes, leaning it shades with the side of its lead.
Brush MakeGraphitePencil() {
  Brush brush = NewPreset();
  brush.name = "Pencil";
  brush.description =
      "Lean it to shade with the side of the lead. Press harder, or go over it again, for darker.";
  brush.useVelocity = false;  // A pencil does not get thinner when it is fast
  brush.useTilt = true;
  brush.grain = 0.9f;
  brush.grainScale = 3.0f;

  auto& graphite = brush.AddCoat("Graphite", 0.45f);
  graphite.paintMethod = PaintMethod::Lead;
  return brush;
}

// Five staff lines, a clef, and a tune that starts over when it is finished.
// Google Cahier: music
Brush MakeMusicStaff() {
  Brush brush = NewPreset();
  brush.name = "Music Staff";
  brush.description = "Five staff lines with a treble clef and the opening of Jingle Bells.";
  brush.usePressure = false;  // printed music is one size, however hard you press

  const float staffOffsets[5] = {-0.70f, -0.35f, 0.0f, 0.35f, 0.70f};
  for (int i = 0; i < 5; ++i) {
    auto& line = brush.AddCoat(std::string("Staff Line ") + std::to_string(i + 1), 0.05f);
    line.lateralOffsetRatio = staffOffsets[i];
  }

  auto& notes =
      brush.AddStampCoat("Clef & Notes", 1.0f, 1.25f, 0.0f, StampDirection::FollowTangent);
  notes.stamps = {TrebleClef(), StampShape{}};  // the empty one leaves room after the clef
  for (const Note& note : kJingleBells) notes.stamps.push_back(NoteShape(note));
  notes.stampRepeatFrom = 2;  // the tune starts over, the clef does not
  return brush;
}

// White puffs with a shaded underside. The snow itself is SnowSimulation, run by the application.
Brush MakeSnowCloud() {
  Brush brush = NewPreset();
  brush.name = "Snow Cloud";
  brush.description =
      "Draw a line to make a cloud. Snow falls from it and collects on the ink below.";
  brush.emitsSnow = true;
  brush.usePressure = false;

  const auto puffs = [&brush](const char* name, ColorRgba color, float width, float gap,
                              float offsetY, uint32_t seed) {
    auto& c = brush.AddStampCoat(name, width, gap, 0.02f);
    c.colorMode = CoatColorMode::FixedColor;
    c.fixedColor = color;
    c.worldOffsetYRatio = offsetY;
    c.Bind(ModulatorSource::StampIndex, ModulatorTarget::RadiusScale, ModulatorWaveform::HashRandom,
           0.7f, 0.55f, 0.37f, 0.0f, seed);
  };
  const ColorRgba shade(170, 188, 214, 255), white(240, 244, 251, 255);

  puffs("Shade", shade, 3.2f, 1.0f, 0.45f, 11u);
  auto& core = brush.AddCoat("Core", 2.6f);
  core.colorMode = CoatColorMode::FixedColor;
  core.fixedColor = white;
  puffs("Body", white, 3.0f, 1.0f, -0.10f, 11u);
  puffs("Crown", white, 2.6f, 1.7f, -1.30f, 29u);
  return brush;
}

// The thickness moves in waves along the line, and comes to rest after the pen lifts.
// Google Cahier: jelly_wobble
Brush MakeJellyWobble() {
  Brush brush = NewPreset();
  brush.name = "Jelly Wobble";
  brush.description =
      "One unified color; width undulates smoothly (0.75x-1.25x) while drawing and settles after "
      "pen lift.";
  brush.isAnimated = true;
  brush.settlingDurationSec = 0.95f;
  brush.AddCoat("Jelly", 1.0f)
      .Bind(ModulatorSource::TimeSinceInput, ModulatorTarget::RadiusScale,
            ModulatorWaveform::TravelingWaveJelly, 1.0f, 0.25f, 0.5f);
  return brush;
}

// The line four times, each copy smaller, less shifted and another color.
// Google Cahier: groovy
Brush MakeGroovy() {
  Brush brush = NewPreset();
  brush.name = "Groovy (1970s Disco)";
  brush.description =
      "4 stacked retro ribbons with stepped isometric offsets and 1970s hue shifts.";

  const struct {
    const char* name;
    float ox;
    float oy;
    float h;
    float l;
    float w;
  } kGroovy[4] = {{"Deep Outline", 0.60f, 1.00f, -35.0f, -0.65f, 1.10f},
                  {"Mid Tone", 0.30f, 0.50f, 180.0f, -0.40f, 1.00f},
                  {"Underline", 0.15f, 0.25f, 90.0f, -0.15f, 0.90f},
                  {"Front Stripe", 0.00f, 0.00f, 0.0f, 0.00f, 0.60f}};

  for (const auto& layer : kGroovy) {
    auto& c = brush.AddUnderlayCoat(layer.name, layer.w, layer.ox, layer.oy, 1.0f, layer.l);
    c.hueOffsetDeg = layer.h;
  }
  return brush;
}

// Four thin strands that sway together, each a quarter of a wave after the last.
// Google Cahier: lace
Brush MakeLaceRibbon() {
  Brush brush = NewPreset();
  brush.name = "Lace Ribbon";
  brush.description = "4 interlaced delicate filigree strands oscillating in quad phase.";

  const struct {
    float phase;
    float l;
  } kLace[4] = {{0.0f, 0.0f}, {kPi * 0.5f, 0.15f}, {kPi, -0.10f}, {kPi * 1.5f, 0.20f}};

  for (int i = 0; i < 4; ++i) {
    auto& c = brush.AddCoat(std::string("Lace Strand ") + std::to_string(i + 1), 0.20f);
    c.opacityScale = 0.85f;
    c.lightnessOffset = kLace[i].l;
    c.BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::LateralOffset,
                   ModulatorWaveform::SineWave, 3.0f, 0.35f, 0.0f, kLace[i].phase);
  }
  return brush;
}

}  // namespace

// Finds the function for a preset. No `default`, so that the compiler warns about a preset that has
// no brush.
Brush BuiltInBrush(BrushPreset preset) {
  // clang-format off
  switch (preset) {
    case BrushPreset::StandardSolid:     return MakeStandardSolid();
    case BrushPreset::Graffiti:          return MakeGraffiti();
    case BrushPreset::FlagBanner:        return MakeFlagBanner();
    case BrushPreset::HolidayLights:     return MakeHolidayLights();
    case BrushPreset::TwistedYarn:       return MakeTwistedYarn();
    case BrushPreset::WetPaint:          return MakeWetPaint();
    case BrushPreset::DropShadow:        return MakeDropShadow();
    case BrushPreset::CalligraphyChisel: return MakeCalligraphyChisel();
    case BrushPreset::FountainPen:       return MakeFountainPen();
    case BrushPreset::Highlighter:       return MakeHighlighter();
    case BrushPreset::Pencil:            return MakePencil();
    case BrushPreset::MusicStaff:        return MakeMusicStaff();
    case BrushPreset::SnowCloud:         return MakeSnowCloud();
    case BrushPreset::JellyWobble:       return MakeJellyWobble();
    case BrushPreset::Groovy:            return MakeGroovy();
    case BrushPreset::LaceRibbon:        return MakeLaceRibbon();
    case BrushPreset::GraphitePencil:    return MakeGraphitePencil();
  }
  // clang-format on
  return MakeStandardSolid();
}

// For a brush menu. A preset added after GraphitePencil needs the loop's end changed.
std::vector<Brush> BuiltInBrushes() {
  std::vector<Brush> brushes;
  // Every BrushPreset, in order
  for (int i = 0; i <= static_cast<int>(BrushPreset::GraphitePencil); ++i) {
    brushes.push_back(BuiltInBrush(static_cast<BrushPreset>(i)));
  }
  return brushes;
}

}  // namespace Folio
