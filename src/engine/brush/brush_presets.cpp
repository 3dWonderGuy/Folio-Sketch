/**
 * =========================================================================================
 * @file src/engine/brush/brush_presets.cpp
 * @brief Folio Stylus & Expressive Multi-Coat Brush Library
 *
 * Presets marked "cahier:" were inspired by and rebuilt from the brushes in Google's
 * Cahier app (https://github.com/android/cahier), Apache License 2.0, and modified for
 * this engine. See NOTICE.
 * =========================================================================================
 */

#include "engine/brush/brush_presets.hpp"
#include <cmath>
#include <string>
#include <string_view>
#include <vector>

namespace Folio {

namespace {
constexpr float kPi = 3.14159265358979323846f;

// A built-in brush keeps one width however fast the pen moves, unless it says otherwise
Brush NewPreset() {
    Brush brush;
    brush.useVelocity = false;
    return brush;
}

// -----------------------------------------------------------------------------
// Music, as stamp shapes. The staff lines are 0.35 line widths apart, so moving one
// step up in pitch is half of that. y points down, so higher notes have a smaller y.
// -----------------------------------------------------------------------------
constexpr float kStaffGap = 0.35f;
constexpr float kThin = 0.022f; // Bar lines, and the short lines above the staff

StampPath Line(float x0, float y0, float x1, float y1, float radius) {
    return { { { x0, y0, radius }, { x1, y1, radius } } };
}
StampPath Dot(float x, float y, float radius) { return { { { x, y, radius } } }; }

// Curls round the second line from the bottom, which is the note G
StampShape TrebleClef() {
    const StampPath curl{ {
        { 0.00f,  0.33f, 0.022f }, { 0.13f,  0.44f, 0.035f }, { 0.03f,  0.60f, 0.050f },
        {-0.19f,  0.55f, 0.060f }, {-0.28f,  0.30f, 0.060f }, {-0.16f,  0.02f, 0.045f },
        { 0.06f, -0.25f, 0.030f }, { 0.19f, -0.55f, 0.030f }, { 0.18f, -0.88f, 0.040f },
        { 0.08f, -1.05f, 0.028f }, {-0.02f, -0.88f, 0.030f }, {-0.02f, -0.55f, 0.045f },
        { 0.06f, -0.05f, 0.042f }, { 0.13f,  0.45f, 0.038f }, { 0.17f,  0.82f, 0.032f },
        { 0.07f,  1.02f, 0.028f }, {-0.09f,  0.97f, 0.030f }
    }, /*curved=*/true };
    return { { curl, Dot(-0.0725f, 0.90f, 0.085f) } };
}

enum class NoteLength { Eighth, Quarter, DottedQuarter, Half, Whole };
struct Note {
    int        step;            // Pitch, in steps above the middle line
    NoteLength length;
    bool       barBefore = false;
};

constexpr Note kJingleBells[] = {
    { 3, NoteLength::Quarter }, { 3, NoteLength::Quarter }, { 3, NoteLength::Half },
    { 3, NoteLength::Quarter, true }, { 3, NoteLength::Quarter }, { 3, NoteLength::Half },
    { 3, NoteLength::Quarter, true }, { 5, NoteLength::Quarter }, { 1, NoteLength::DottedQuarter },
    { 2, NoteLength::Eighth }, { 3, NoteLength::Whole, true }
};

StampShape NoteShape(const Note& note) {
    StampShape shape;
    const float y = -0.5f * kStaffGap * static_cast<float>(note.step);

    // The bar line in front of it
    if (note.barBefore) shape.paths.push_back(Line(-0.62f, -2.0f * kStaffGap, -0.62f, 2.0f * kStaffGap, kThin));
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
            ring.points.push_back({ 0.94f * ringX - 0.34f * ringY, y - 0.34f * ringX - 0.94f * ringY, 0.038f });
        }
        shape.paths.push_back(std::move(ring));
    } else {
        shape.paths.push_back(Line(-0.05f, y + 0.022f, 0.05f, y - 0.022f, 0.14f));
    }
    if (note.length == NoteLength::DottedQuarter) shape.paths.push_back(Dot(0.3205f, y - 0.09f, 0.05f));
    if (note.length == NoteLength::Whole) return shape; // no stem

    // The stem points back into the staff: down from a high note, up from a low one
    const float down = y < 0.0f ? 1.0f : -1.0f;
    const float stemX = -0.155f * down;
    const float stemEnd = y + 1.05f * down;
    shape.paths.push_back(Line(stemX, y, stemX, stemEnd, 0.028f));
    if (note.length == NoteLength::Eighth) {
        shape.paths.push_back({ {
            { stemX, stemEnd, 0.035f }, { stemX + 0.08f, stemEnd - 0.22f * down, 0.050f },
            { stemX + 0.24f, stemEnd - 0.40f * down, 0.038f }, { stemX + 0.20f, stemEnd - 0.68f * down, 0.012f }
        }, /*curved=*/true });
    }
    return shape;
}

} // namespace

std::vector<Brush> BuiltInBrushes() {
    std::vector<Brush> presets;
    presets.reserve(13);

    // =========================================================================
    // 0. Standard Solid (Baseline)
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Standard Solid";
        r.description = "Baseline single-coat smooth capsule ink.";
        r.AddCoat("Solid Core", 1.0f);
        presets.push_back(r);
    }

    // =========================================================================
    // 1. Graffiti Spray (cahier: graffiti.brushfamily)
    // Opaque halo + black outline + hue-mirrored core
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Graffiti Spray";
        r.description = "Google Graffiti: base-color halo, thick black outline and a core whose hue shifts smoothly along the stroke.";

        r.AddCoat("Outer Halo", 1.30f)
         .BindNoiseToWidth(0.95f, 1.05f, 0.2f, 3u);

        auto& outline = r.AddCoat("Black Outline", 1.05f);
        outline.colorMode = CoatColorMode::FixedColor;
        outline.fixedColor = ColorRgba(12, 12, 16, 255);
        outline.BindNoiseToWidth(0.95f, 1.10f, 0.2f, 3u);

        r.AddCoat("Hue-Shifting Core", 0.55f)
         .BindNoiseToWidth(0.8f, 1.2f, 0.2f, 3u)
         .BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::HueShiftDeg, ModulatorWaveform::MirrorCycle, 10.0f, 115.0f);

        presets.push_back(r);
    }

    // =========================================================================
    // 2. Flag Banner (cahier: flag_banner.brushfamily)
    // Flat-based rainbow triangles hanging downward from a string
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Flag Banner";
        r.description = "Google Flag Banner: rainbow triangular flags whose flat top sits on the string and hang downward.";

        auto& flags = r.AddStampCoat("Pennant Flags", 1.0f, 1.20f, 0.0f, StampDirection::NormalHangDown);
        flags.stamps = { StampShape::Triangle(0.95f, 1.25f) };
        flags.startSkipBrushSizes = 0.7f;
        flags.endSkipBrushSizes = 0.7f;
        flags.Bind(ModulatorSource::StampIndex, ModulatorTarget::HueShiftDeg, ModulatorWaveform::Linear, 0.0f, 60.0f, 1.0f);

        auto& str = r.AddCoat("String", 0.10f);
        str.colorMode = CoatColorMode::FixedColor;
        str.fixedColor = ColorRgba(15, 15, 18, 255);

        presets.push_back(r);
    }

    // =========================================================================
    // 3. Holiday Lights (cahier: holiday_lights.brushfamily)
    // 4 coats: double wire (+/-0.25 offset), sockets, alternating blinking bulbs
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Holiday Lights";
        r.description = "Google Holiday Lights: twisted wires with sockets and bulbs that blink live while drawing.";
        r.isAnimated = true;
        r.settlingDurationSec = 0.65f;

        for (int w = 0; w < 2; ++w) {
            auto& wire = r.AddCoat((w == 0) ? "Twisted Wire A" : "Twisted Wire B", 0.12f);
            wire.colorMode = CoatColorMode::FixedColor;
            wire.fixedColor = (w == 0) ? ColorRgba(35, 45, 38, 255) : ColorRgba(25, 35, 28, 255);
            wire.BindPeriodic(
                ModulatorSource::ArcLength,
                ModulatorTarget::LateralOffset,
                ModulatorWaveform::SineWave,
                5.0f,
                0.25f,
                0.0f,
                (w == 0) ? 0.0f : kPi
            );
        }

        auto& sockets = r.AddStampCoat("Bulb Sockets", 0.32f, 2.0f, 0.40f, StampDirection::PerpendicularAlternate);
        sockets.startSkipBrushSizes = 1.0f;
        sockets.lateralOffsetRatio = 0.20f;
        sockets.alternateLateralByStamp = true;
        sockets.radiusEndRatio = 0.90f;
        sockets.colorMode = CoatColorMode::FixedColor;
        sockets.fixedColor = ColorRgba(20, 28, 22, 255);

        auto& bulbs = r.AddStampCoat("Glowing Bulbs", 0.40f, 2.0f, 0.80f, StampDirection::PerpendicularAlternate);
        bulbs.startSkipBrushSizes = 1.0f;
        bulbs.lateralOffsetRatio = 0.45f;
        bulbs.alternateLateralByStamp = true;
        bulbs.radiusEndRatio = 0.65f;
        bulbs.Bind(ModulatorSource::StampIndex, ModulatorTarget::HueShiftDeg, ModulatorWaveform::Linear, 0.0f, 360.0f, 0.20f)
             .Bind(ModulatorSource::TimeSinceInput, ModulatorTarget::LightnessShift, ModulatorWaveform::BlinkPulseClamped, 0.10f, 0.42f, 1.666f);

        presets.push_back(r);
    }

    // =========================================================================
    // 4. Twisted Yarn (cahier: twisted_yarn.brushfamily)
    // Two bumpy strands weaving over/under each other
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Twisted Yarn";
        r.description = "Google Twisted Yarn: two solid-color strands built from stacked round bumps that weave over and under each other.";

        constexpr float kTwist = 3.0f; // Length of one full twist, in line widths
        for (const bool second : { false, true }) {
            auto& strand = r.AddStampCoat(second ? "Strand 2" : "Strand 1", 0.55f, 0.40f, 0.0f);
            strand.stamps = { StampShape::Dot() };
            strand.weaveWithNext = !second;
            strand.hueOffsetDeg = second ? 180.0f : 0.0f; // the opposite colour

            // Sways from side to side; the second strand is half a twist behind the first
            const float phase = second ? kPi : 0.0f;
            strand.BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::LateralOffset,
                                ModulatorWaveform::SineWave, kTwist, 0.38f, 0.0f, phase);
            // On top while it sways one way, underneath and a little darker on the way back
            strand.BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::Depth,
                                ModulatorWaveform::SineWave, kTwist, 1.0f, 0.0f, phase - 0.5f * kPi);
            strand.BindPeriodic(ModulatorSource::ArcLength, ModulatorTarget::LightnessShift,
                                ModulatorWaveform::AlternateSwap, kTwist, -0.05f, -0.05f, phase + 0.5f * kPi);
            // Bumps: lighter and darker in turn (the small phase keeps it off the edge), not all one size
            strand.Bind(ModulatorSource::StampIndex, ModulatorTarget::LightnessShift,
                        ModulatorWaveform::AlternateSwap, 0.01f, -0.04f, 0.5f, 0.1f);
            strand.Bind(ModulatorSource::StampIndex, ModulatorTarget::RadiusScale,
                        ModulatorWaveform::HashRandom, 0.88f, 0.24f, 1.0f, 0.0f, second ? 78u : 77u);
        }
        presets.push_back(r);
    }

    // =========================================================================
    // 5. Wet Paint (cahier: wet_paint.brushfamily)
    // Gravity drips + main paint ribbon
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Wet Paint (Gravity Drips)";
        r.description = "Wet paint that runs: drips form on the lower edge, longer where the pen moved slowly.";
        r.isAnimated = true;
        r.settlingDurationSec = 2.3f;

        // A drop hanging down: thick at the top, a thin neck, and a bead at the bottom
        const StampShape drop{ { { { { 0.0f, 0.0f, 0.50f }, { 0.35f, 0.0f, 0.22f }, { 0.75f, 0.0f, 0.18f }, { 1.0f, 0.0f, 0.34f } } } } };
        // A small shine on the left of the bead
        const StampShape glint{ { { { { 0.98f, 0.12f, 0.06f } } } } };

        for (const bool shiny : { false, true }) {
            auto& drips = r.AddStampCoat(shiny ? "Drip Shine" : "Drips", 0.40f, 0.62f, 0.0f, StampDirection::GravityDown);
            drips.stamps = { shiny ? glint : drop };
            drips.lightnessOffset = shiny ? 0.30f : 0.0f;
            drips.worldOffsetYRatio = 0.07f;

            // Both coats use the same rules and seeds, so each shine lands on its drop.
            // Not evenly spaced, and not all as thick
            drips.BindPeriodic(ModulatorSource::StampIndex, ModulatorTarget::WorldOffsetX,
                               ModulatorWaveform::HashRandom, 1.0f, 0.37f, -0.185f, 0.0f, 53u);
            drips.Bind(ModulatorSource::StampIndex, ModulatorTarget::RadiusScale,
                       ModulatorWaveform::HashRandom, 0.55f, 0.5f, 1.0f, 0.0f, 41u);
            // Length: a few long, many too short to show under the paint. Two rules with the same
            // random number multiply, which makes long ones rarer.
            drips.Bind(ModulatorSource::StampIndex, ModulatorTarget::StampLength,
                       ModulatorWaveform::HashRandom, -8.8f, 22.0f, 1.0f, 0.0f, 37u);
            drips.Bind(ModulatorSource::StampIndex, ModulatorTarget::StampLength,
                       ModulatorWaveform::HashRandom, 0.0f, 1.0f, 1.0f, 0.0f, 37u);
            // Paint pools where the pen is slow; above 250 mm/s nothing runs
            drips.Bind(ModulatorSource::Velocity, ModulatorTarget::StampLength,
                       ModulatorWaveform::Linear, 1.15f, -1.0f, 1.0f / 220.0f);
            // Runs down over 1.6 seconds
            drips.Bind(ModulatorSource::TimeSinceInput, ModulatorTarget::StampLength,
                       ModulatorWaveform::EaseOutClamped, 0.0f, 1.0f, 1.0f / 1.6f);
        }

        r.AddCoat("Paint", 1.0f).BindNoiseToWidth(0.88f, 1.18f, 0.22f, 9u);

        auto& shine = r.AddCoat("Wet Shine", 0.14f);
        shine.lightnessOffset = 0.28f;
        shine.BindNoiseToWidth(-0.5f, 1.6f, 0.11f, 21u); // broken into glints
        shine.worldOffsetYRatio = -0.22f;

        presets.push_back(r);
    }

    // =========================================================================
    // 6. 3D Drop Shadow (cahier: shadow.brushfamily)
    // Offset darkened shadow coat beneath foreground stroke
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "3D Drop Shadow";
        r.description = "Google Shadow: offset darkened copy of the base color beneath the stroke.";

        auto& shadow = r.AddUnderlayCoat("Cast Shadow", 1.05f, 0.45f, 0.65f, 0.65f, -0.22f);
        shadow.colorMode = CoatColorMode::InheritBase;

        r.AddCoat("Foreground Stroke", 1.0f);

        presets.push_back(r);
    }

    // =========================================================================
    // 7. Calligraphy Chisel (cahier: calligraphy.brushfamily)
    // Direction-sensitive nib
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Calligraphy Chisel";
        r.description = "Broad-edge nib held at 45 degrees: thick going down-right, thin going up-right.";
        r.unionOverlap = true;

        r.AddCoat("Chisel Nib", 1.2f).SetNib(NibShape::Chisel, 3.5f, -0.25f * kPi);

        presets.push_back(r);
    }

    // =========================================================================
    // 8-10. Standard Pens: Fountain, Highlighter
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Fountain Pen";
        r.description = "Pressure and speed sensitive line: thick when slow, thin when fast.";
        r.usePressure = true;
        r.useVelocity = true;
        r.AddCoat("Nib", 0.80f)
         .BindRange(ModulatorSource::Pressure, ModulatorTarget::RadiusScale, 0.3f, 1.4f)
         .BindRange(ModulatorSource::InkFlow, ModulatorTarget::RadiusScale, 0.35f, 1.0f);
        presets.push_back(r);
    }
    {
        Brush r = NewPreset();
        r.name = "Highlighter";
        r.description = "Wide translucent stroke; overlaps never darken (set-union), joins are seamless.";
        r.usePressure = false;
        r.opacity = 0.38f;
        r.unionOverlap = true;
        auto& highlight = r.AddCoat("Highlight", 1.9f);
        highlight.blendMode = CoatBlendMode::MaxUnion;
        presets.push_back(r);
    }

    // =========================================================================
    // 12. Shading Pencil (cahier: shading_pencil.brushfamily)
    // Grainy graphite body (pressure -> opacity, tilt -> width) + loose specks
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Shading Pencil";
        r.description = "Google Shading Pencil: paper-grain graphite; light pressure is faint, tilt widens it to shade, specks add texture.";
        r.usePressure = false;
        r.useTilt = true;
        r.unionOverlap = true;
        r.grain = 0.85f;
        r.grainScale = 2.4f;

        auto& body = r.AddCoat("Graphite Body", 0.55f);
        body.blendMode = CoatBlendMode::MaxUnion;
        // useTilt widens it, so there is no rule for tilt here
        body.BindRange(ModulatorSource::Pressure, ModulatorTarget::OpacityScale, 0.12f, 1.0f);

        auto& specks = r.AddStampCoat("Graphite Specks", 0.10f, 0.22f, 0.0f);
        specks.stampLengthMm = 0.1f;
        specks.opacityScale = 0.55f;

        BrushModulator lat;
        lat.source = ModulatorSource::StampIndex;
        lat.waveform = ModulatorWaveform::HashRandom;
        lat.target = ModulatorTarget::LateralOffset;
        lat.amplitudeRatio = 0.9f;
        lat.bias = -0.5f;
        lat.seed = 31u;
        specks.modulators.push_back(lat);

        specks.Bind(ModulatorSource::StampIndex, ModulatorTarget::RadiusScale, ModulatorWaveform::HashRandom, 0.4f, 1.2f, 0.5f, 0.0f, 57u);

        presets.push_back(r);
    }

    // =========================================================================
    // 13. Music Staff (cahier: music.brushfamily)
    // Staff lines + treble clef/notes + bar lines
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Music Staff";
        r.description = "Five staff lines with a treble clef and the opening of Jingle Bells.";
        r.usePressure = false; // printed music is one size, however hard you press

        const float staffOffsets[5] = { -0.70f, -0.35f, 0.0f, 0.35f, 0.70f };
        for (int i = 0; i < 5; ++i) {
            auto& line = r.AddCoat(std::string("Staff Line ") + std::to_string(i + 1), 0.05f);
            line.lateralOffsetRatio = staffOffsets[i];
        }

        auto& notes = r.AddStampCoat("Clef & Notes", 1.0f, 1.25f, 0.0f, StampDirection::FollowTangent);
        notes.stamps = { TrebleClef(), StampShape{} }; // the empty one leaves room after the clef
        for (const Note& note : kJingleBells) notes.stamps.push_back(NoteShape(note));
        notes.stampRepeatFrom = 2; // the tune starts over, the clef does not

        presets.push_back(r);
    }

    // =========================================================================
    // Snow Cloud: the drawn line becomes a cloud that SnowSimulation snows from
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Snow Cloud";
        r.description = "Draw a line to make a cloud. Snow falls from it and collects on the ink below.";
        r.emitsSnow = true;
        r.usePressure = false;

        const auto puffs = [&r](const char* name, ColorRgba color, float width, float gap,
                                float offsetY, uint32_t seed) {
            auto& c = r.AddStampCoat(name, width, gap, 0.02f);
            c.colorMode = CoatColorMode::FixedColor;
            c.fixedColor = color;
            c.worldOffsetYRatio = offsetY;
            c.Bind(ModulatorSource::StampIndex, ModulatorTarget::RadiusScale,
                   ModulatorWaveform::HashRandom, 0.7f, 0.55f, 0.37f, 0.0f, seed);
        };
        const ColorRgba shade(170, 188, 214, 255), white(240, 244, 251, 255);

        puffs("Shade", shade, 3.2f, 1.0f, 0.45f, 11u);
        auto& core = r.AddCoat("Core", 2.6f);
        core.colorMode = CoatColorMode::FixedColor;
        core.fixedColor = white;
        puffs("Body", white, 3.0f, 1.0f, -0.10f, 11u);
        puffs("Crown", white, 2.6f, 1.7f, -1.30f, 29u);
        presets.push_back(r);
    }

    // =========================================================================
    // 14. Jelly Wobble (cahier: jelly_wobble.brushfamily)
    // Single color, smoothly undulating width
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Jelly Wobble";
        r.description = "Google Jelly Wobble: one unified color; width undulates smoothly (0.75x-1.25x) while drawing and settles after pen lift.";
        r.isAnimated = true;
        r.settlingDurationSec = 0.95f;
        r.AddCoat("Jelly", 1.0f)
         .Bind(ModulatorSource::TimeSinceInput, ModulatorTarget::RadiusScale, ModulatorWaveform::TravelingWaveJelly, 1.0f, 0.25f, 0.5f);
        presets.push_back(r);
    }

    // =========================================================================
    // 15. Groovy Disco (cahier: groovy.brushfamily)
    // 4 stacked retro coats with stepped offsets and 1970s hue shifts
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Groovy (1970s Disco)";
        r.description = "Google Groovy: 4 stacked retro ribbons with stepped isometric offsets and 1970s hue shifts.";

        const struct { const char* name; float ox; float oy; float h; float l; float w; } kGroovy[4] = {
            { "Deep Outline", 0.60f, 1.00f, -35.0f, -0.65f, 1.10f },
            { "Mid Tone", 0.30f, 0.50f, 180.0f, -0.40f, 1.00f },
            { "Underline", 0.15f, 0.25f,  90.0f, -0.15f, 0.90f },
            { "Front Stripe", 0.00f, 0.00f,   0.0f,   0.00f, 0.60f }
        };

        for (const auto& layer : kGroovy) {
            auto& c = r.AddUnderlayCoat(layer.name, layer.w, layer.ox, layer.oy, 1.0f, layer.l);
            c.hueOffsetDeg = layer.h;
        }
        presets.push_back(r);
    }

    // =========================================================================
    // 16. Lace Ribbon (cahier: lace.brushfamily)
    // 4 filigree strands oscillating in quad phase
    // =========================================================================
    {
        Brush r = NewPreset();
        r.name = "Lace Ribbon";
        r.description = "Google Lace: 4 interlaced delicate filigree strands oscillating in quad phase.";

        const struct { float phase; float l; } kLace[4] = {
            { 0.0f,         0.0f  },
            { kPi * 0.5f,   0.15f },
            { kPi,         -0.10f },
            { kPi * 1.5f,   0.20f }
        };

        for (int i = 0; i < 4; ++i) {
            auto& c = r.AddCoat(std::string("Lace Strand ") + std::to_string(i + 1), 0.20f);
            c.opacityScale = 0.85f;
            c.lightnessOffset = kLace[i].l;
            c.BindPeriodic(
                ModulatorSource::ArcLength,
                ModulatorTarget::LateralOffset,
                ModulatorWaveform::SineWave,
                3.0f,
                0.35f,
                0.0f,
                kLace[i].phase
            );
        }
        presets.push_back(r);
    }

    return presets;
}

Brush BuiltInBrush(BrushPreset preset) {
    auto allPresets = BuiltInBrushes();

    auto findByName = [&](std::string_view name) -> Brush {
        for (const auto& p : allPresets) {
            if (p.name == name) return p;
        }
        return allPresets.empty() ? Brush{} : allPresets.front();
    };

    switch (preset) {
        case BrushPreset::BallpointPen:  return findByName("Standard Solid");
        case BrushPreset::FountainPen:   return findByName("Fountain Pen");
        case BrushPreset::Highlighter:       return findByName("Highlighter");
        case BrushPreset::Pencil:            return findByName("Shading Pencil");
        case BrushPreset::CalligraphyChisel: return findByName("Calligraphy Chisel");
        case BrushPreset::WetPaint:          return findByName("Wet Paint (Gravity Drips)");
        case BrushPreset::Graffiti:      return findByName("Graffiti Spray");
        case BrushPreset::HolidayLights: return findByName("Holiday Lights");
        case BrushPreset::TwistedYarn:   return findByName("Twisted Yarn");
        case BrushPreset::MusicStaff:    return findByName("Music Staff");
    }
    return findByName("Standard Solid");
}


} // namespace Folio
