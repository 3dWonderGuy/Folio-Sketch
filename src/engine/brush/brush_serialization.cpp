/**
 * @file src/engine/brush/brush_serialization.cpp
 * @brief Saves a brush as text, and reads it back.
 *
 * The text is one "key=value" per line. A line in brackets starts a new part, which belongs to the
 * one above it:
 *
 *   folio-brush 1
 *   name=Flags
 *   widthMm=2.5
 *   [coat]
 *   name=Pennant Flags
 *   [modulator]          a rule of that coat
 *   source=6
 *   [stamp]              a shape of that coat
 *   [path]               a line of that shape
 *   points=0 0 0.05 1 0 0.05
 *
 * Each field is listed once, in the ...Fields functions below. Saving calls them with a Writer,
 * which prints every field; loading calls them with a Reader for each line, which fills in the
 * field with that name. So a new setting needs one new line here, and can't be saved but not
 * loaded.
 */

#include "engine/brush/brush_serialization.hpp"

#include <algorithm>
#include <cmath>
#include <locale>
#include <sstream>
#include <type_traits>

namespace Folio {
namespace {

// The first line of every saved brush. The number is the version of the format.
constexpr std::string_view kHeader = "folio-brush 1";

// Limits, so that a damaged or hostile file can't use up the memory.
constexpr size_t kMaxItems = 64;  // Coats in a brush; rules and stamps in a coat; paths in a stamp
constexpr size_t kMaxPathPoints = 1024;  // Points in one line of a stamp shape
constexpr float kMaxNumber = 1e6f;  // Far above any sensible setting. Larger ones are not loaded.

// A choice from a list, saved as its number. Numbers after `last` are not loaded.
template <typename E>
struct Ranged {
  E& value;
  std::remove_const_t<E> last;
};

// -------------------------------------------------------------------------------------------------
// What is saved. Each function names every field of one struct and hands it to `field`.
// -------------------------------------------------------------------------------------------------

// The brush itself. Its coats follow in their own parts.
template <typename F, typename R>
void BrushFields(F&& field, R& r) {
  // What it is called
  field("name", r.name);
  field("description", r.description);

  // The pen
  field("widthMm", r.widthMm);
  field("color", r.color);
  field("pattern", Ranged{r.pattern, StrokePattern::Custom});

  // Movement
  field("isAnimated", r.isAnimated);
  field("settlingDurationSec", r.settlingDurationSec);

  // How it is painted
  field("opacity", r.opacity);
  field("grain", r.grain);
  field("grainScale", r.grainScale);
  field("unionOverlap", r.unionOverlap);

  // What the pen may change
  field("usePressure", r.usePressure);
  field("useVelocity", r.useVelocity);
  field("useTilt", r.useTilt);
  field("speedThinning", r.speedThinning);

  // The ends
  field("startPointWidths", r.startPointWidths);
  field("endPointWidths", r.endPointWidths);

  // Effects
  field("emitsSnow", r.emitsSnow);
}

// One coat, without its rules and stamps.
template <typename F, typename C>
void CoatFields(F&& field, C& c) {
  // Name and thickness
  field("name", c.name);
  field("widthScale", c.widthScale);
  field("radiusEndRatio", c.radiusEndRatio);

  // Stamps: how far apart, how long, and turned how far
  field("stampGapMm", c.stampGapMm);
  field("stampGapRatio", c.stampGapRatio);
  field("stampLengthMm", c.stampLengthMm);
  field("stampLengthRatio", c.stampLengthRatio);
  field("stampAngleRad", c.stampAngleRad);

  // Moved sideways from the line
  field("lateralOffsetMm", c.lateralOffsetMm);
  field("lateralOffsetRatio", c.lateralOffsetRatio);
  field("alternateLateralByStamp", c.alternateLateralByStamp);

  // No stamps this close to the ends
  field("startSkipBrushSizes", c.startSkipBrushSizes);
  field("endSkipBrushSizes", c.endSkipBrushSizes);

  // Moved across and down the page
  field("worldOffsetX", c.worldOffsetX);
  field("worldOffsetXRatio", c.worldOffsetXRatio);
  field("worldOffsetY", c.worldOffsetY);
  field("worldOffsetYRatio", c.worldOffsetYRatio);

  // Color
  field("fixedColor", c.fixedColor);
  field("hueOffsetDeg", c.hueOffsetDeg);
  field("lightnessOffset", c.lightnessOffset);
  field("opacityScale", c.opacityScale);

  // Order of the stamps, and weaving
  field("stampRepeatFrom", c.stampRepeatFrom);
  field("weaveWithNext", c.weaveWithNext);

  // Choices from a list
  field("blendMode", Ranged{c.blendMode, CoatBlendMode::MaxUnion});
  field("paintMethod", Ranged{c.paintMethod, PaintMethod::Lead});
  field("stampDirection", Ranged{c.stampDirection, StampDirection::NormalHangDown});
  field("colorMode", Ranged{c.colorMode, CoatColorMode::InvertBase});

  // The pen tip
  field("nib.shape", Ranged{c.nib.shape, NibShape::Chisel});
  field("nib.aspectRatio", c.nib.aspectRatio);
  field("nib.angleRad", c.nib.angleRad);
  field("nib.followPath", c.nib.followPath);
  field("nib.roundness", c.nib.roundness);

  // The lead of a pencil
  field("lead.wideFromRad", c.lead.wideFromRad);
  field("lead.widestAtRad", c.lead.widestAtRad);
  field("lead.sideRatio", c.lead.sideRatio);
  field("lead.fade", c.lead.fade);
  field("lead.darkness", c.lead.darkness);
  field("lead.hardness", c.lead.hardness);
}

// One rule.
template <typename F, typename M>
void ModulatorFields(F&& field, M& m) {
  // What is measured, the curve it goes through, and what it changes
  field("source", Ranged{m.source, ModulatorSource::InkFlow});
  field("waveform", Ranged{m.waveform, ModulatorWaveform::SpringSettle});
  field("target", Ranged{m.target, ModulatorTarget::Depth});

  // The wave: how long, and where it starts
  field("frequency", m.frequency);
  field("periodInBrushSizes", m.periodInBrushSizes);
  field("phase", m.phase);

  // How strong
  field("amplitude", m.amplitude);
  field("amplitudeRatio", m.amplitudeRatio);
  field("bias", m.bias);

  // For random curves
  field("seed", m.seed);
}

// One line of a stamp shape.
template <typename F, typename P>
void PathFields(F&& field, P& p) {
  field("curved", p.curved);
  field("points", p.points);
}

// -------------------------------------------------------------------------------------------------
// Saving: prints a field as "key=value". One function per kind of value.
// -------------------------------------------------------------------------------------------------

// Prints fields.
struct Writer {
  std::ostringstream& out;  // The text so far

  // Text. A line break would end the value early, so it is written as \n, and \ as \\.
  void operator()(const char* key, const std::string& v) const {
    out << key << '=';
    for (const char ch : v) {
      if (ch == '\\')
        out << "\\\\";
      else if (ch == '\n')
        out << "\\n";
      else if (ch == '\r')
        out << "\\r";
      else
        out << ch;
    }
    out << '\n';
  }

  // Red, green, blue, opacity
  void operator()(const char* key, const ColorRgba& v) const {
    out << key << '=' << int(v.r) << ' ' << int(v.g) << ' ' << int(v.b) << ' ' << int(v.a) << '\n';
  }

  // x, y and radius of each point
  void operator()(const char* key, const std::vector<StampPoint>& v) const {
    out << key << '=';
    for (const StampPoint& p : v) out << p.x << ' ' << p.y << ' ' << p.radius << ' ';
    out << '\n';
  }

  // A choice from a list
  template <typename E>
  void operator()(const char* key, Ranged<E> v) const {
    out << key << '=' << static_cast<int>(v.value) << '\n';
  }

  // A number, or yes/no as 1 or 0
  template <typename T>
    requires std::is_arithmetic_v<T>
  void operator()(const char* key, const T& v) const {
    out << key << '=' << v << '\n';
  }
};

// -------------------------------------------------------------------------------------------------
// Loading: holds one line of the file, and fills in the field with that name. The other fields, and
// a value that can't be read, are left as they were.
// -------------------------------------------------------------------------------------------------

// Fills in fields.
struct Reader {
  std::string_view key;      // The part of the line before "="
  const std::string& value;  // The part after it

  // Reads a number. Returns false, and leaves v alone, if the text is not one.
  template <typename T>
  static bool Number(const std::string& text, T& v) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());  // "1.5", whatever the application's locale is

    T parsed{};
    if (!(in >> parsed)) return false;

    // Too large to be a real setting
    if constexpr (std::is_floating_point_v<T>) {
      if (!(std::abs(parsed) <= kMaxNumber)) return false;
    }

    v = parsed;
    return true;
  }

  // Text
  void operator()(const char* name, std::string& v) const {
    if (key != name) return;

    // Undo what saving did to line breaks and backslashes
    v.clear();
    for (size_t i = 0; i < value.size(); ++i) {
      if (value[i] == '\\' && i + 1 < value.size()) {
        // \n and \r become line breaks; after any other backslash comes the character itself
        const char next = value[++i];
        v += next == 'n' ? '\n' : next == 'r' ? '\r' : next;
      } else {
        v += value[i];
      }
    }
  }

  // Red, green, blue, opacity. All four must be there.
  void operator()(const char* name, ColorRgba& v) const {
    if (key != name) return;

    std::istringstream in(value);
    in.imbue(std::locale::classic());

    int r = 0, g = 0, b = 0, a = 0;
    if (in >> r >> g >> b >> a) {
      v = ColorRgba(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(b),
                    static_cast<uint8_t>(a));
    }
  }

  // x, y and radius of each point, until the text ends or a number makes no sense
  void operator()(const char* name, std::vector<StampPoint>& v) const {
    if (key != name) return;

    std::istringstream in(value);
    in.imbue(std::locale::classic());

    v.clear();
    StampPoint p;
    while (v.size() < kMaxPathPoints && in >> p.x >> p.y >> p.radius &&
           std::max({std::abs(p.x), std::abs(p.y), std::abs(p.radius)}) <= kMaxNumber)
      v.push_back(p);
  }

  // A choice from a list. A number that is not in the list is skipped.
  template <typename E>
  void operator()(const char* name, Ranged<E> v) const {
    int n = 0;
    if (key == name && Number(value, n) && n >= 0 && n <= static_cast<int>(v.last))
      v.value = static_cast<E>(n);
  }

  // A number, or yes/no as 1 or 0
  template <typename T>
    requires std::is_arithmetic_v<T>
  void operator()(const char* name, T& v) const {
    if (key == name) Number(value, v);
  }
};

}  // namespace

// Writes the parts in the order ParseBrush expects: each coat, then its rules, then its stamps.
std::string SerializeBrush(const Brush& brush) {
  std::ostringstream out;
  // "1.5" and not "1,5", whatever language the computer is set to
  out.imbue(std::locale::classic());
  out.precision(9);  // Enough digits for a float to come back exactly the same

  // First the header, then the brush itself
  out << kHeader << '\n';
  const Writer write{out};
  BrushFields(write, brush);

  // Then its coats, from the bottom one up
  for (const BrushCoatSpec& coat : brush.coats) {
    out << "[coat]\n";
    CoatFields(write, coat);

    // The rules of this coat
    for (const BrushModulator& mod : coat.modulators) {
      out << "[modulator]\n";
      ModulatorFields(write, mod);
    }

    // Its stamps, each with the lines it is drawn with
    for (const StampShape& stamp : coat.stamps) {
      out << "[stamp]\n";
      for (const StampPath& path : stamp.paths) {
        out << "[path]\n";
        PathFields(write, path);
      }
    }
  }

  return out.str();
}

// Reads line by line. Unknown fields are skipped, so a brush saved by a slightly newer version
// still loads. A wrong header, or a part without the part it belongs to, gives nothing.
std::optional<Brush> ParseBrush(std::string_view text) {
  Brush brush;

  // The part of the file we are in, so which struct the next field belongs to
  enum class Section { Brush, Coat, Modulator, Stamp, Path } section = Section::Brush;

  bool headerSeen = false;  // Whether the first line has been read

  while (!text.empty()) {
    // Take the next line off the front
    const size_t end = text.find('\n');
    std::string_view line = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);

    // Files from Windows end their lines with \r\n
    if (!line.empty() && line.back() == '\r') line.remove_suffix(1);

    if (!headerSeen) {
      // The first line. If it is anything else, this is not a brush, or it is from a newer version
      // of the format.
      if (line != kHeader) return std::nullopt;
      headerSeen = true;
    } else if (line == "[coat]") {
      // A new coat, on top of the ones before it
      if (brush.coats.size() >= kMaxItems) return std::nullopt;

      brush.coats.emplace_back();
      section = Section::Coat;
    } else if (line == "[modulator]") {
      // A new rule, for the coat above it
      if (brush.coats.empty() || brush.coats.back().modulators.size() >= kMaxItems)
        return std::nullopt;

      brush.coats.back().modulators.emplace_back();
      section = Section::Modulator;
    } else if (line == "[stamp]") {
      // A new stamp, for the coat above it. It has no fields of its own, only paths.
      if (brush.coats.empty() || brush.coats.back().stamps.size() >= kMaxItems) return std::nullopt;

      brush.coats.back().stamps.emplace_back();
      section = Section::Stamp;
    } else if (line == "[path]") {
      // A new line of the drawing, for the stamp above it
      if (brush.coats.empty() || brush.coats.back().stamps.empty()) return std::nullopt;

      auto& paths = brush.coats.back().stamps.back().paths;
      if (paths.size() >= kMaxItems) return std::nullopt;

      paths.emplace_back();
      section = Section::Path;
    } else if (const size_t equals = line.find('='); equals != std::string_view::npos) {
      // A "key=value" line: a field of the part we are in
      const std::string value(line.substr(equals + 1));
      const Reader read{line.substr(0, equals), value};

      // Offer it to every field of that part; the one with the same name takes it
      if (section == Section::Brush)
        BrushFields(read, brush);
      else if (section == Section::Coat)
        CoatFields(read, brush.coats.back());
      else if (section == Section::Modulator)
        ModulatorFields(read, brush.coats.back().modulators.back());
      else if (section == Section::Path)
        PathFields(read, brush.coats.back().stamps.back().paths.back());
    }
  }

  if (!headerSeen) return std::nullopt;  // The text was empty
  return brush;
}

}  // namespace Folio
