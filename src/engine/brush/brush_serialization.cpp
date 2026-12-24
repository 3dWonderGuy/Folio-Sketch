/**
 * =========================================================================================
 * @file src/engine/brush/brush_serialization.cpp
 * @brief Text form of a Brush. Each field is listed once, for writing and reading.
 * =========================================================================================
 */

#include "engine/brush/brush_serialization.hpp"
#include <locale>
#include <sstream>
#include <type_traits>

namespace Folio {
namespace {

constexpr std::string_view kHeader = "folio-brush 1";
constexpr size_t kMaxItems = 64; // coats per brush, modulators per coat

template <typename E>
struct Ranged { E& value; std::remove_const_t<E> last; }; // an enum that must not load out of range

template <typename F, typename R>
void BrushFields(F&& field, R& r) {
    field("name", r.name);
    field("description", r.description);
    field("widthMm", r.widthMm);
    field("color", r.color);
    field("pattern", Ranged{ r.pattern, StrokePattern::Custom });
    field("isAnimated", r.isAnimated);
    field("settlingDurationSec", r.settlingDurationSec);
    field("opacity", r.opacity);
    field("grain", r.grain);
    field("grainScale", r.grainScale);
    field("unionOverlap", r.unionOverlap);
    field("usePressure", r.usePressure);
    field("useVelocity", r.useVelocity);
    field("useTilt", r.useTilt);
    field("emitsSnow", r.emitsSnow);
}

template <typename F, typename C>
void CoatFields(F&& field, C& c) {
    field("name", c.name);
    field("widthScale", c.widthScale);
    field("radiusEndRatio", c.radiusEndRatio);
    field("particleGapMm", c.particleGapMm);
    field("particleGapRatio", c.particleGapRatio);
    field("particleLengthMm", c.particleLengthMm);
    field("particleLengthRatio", c.particleLengthRatio);
    field("particleAngleRad", c.particleAngleRad);
    field("lateralOffsetMm", c.lateralOffsetMm);
    field("lateralOffsetRatio", c.lateralOffsetRatio);
    field("alternateLateralByParticle", c.alternateLateralByParticle);
    field("startSkipBrushSizes", c.startSkipBrushSizes);
    field("endSkipBrushSizes", c.endSkipBrushSizes);
    field("worldOffsetX", c.worldOffsetX);
    field("worldOffsetXRatio", c.worldOffsetXRatio);
    field("worldOffsetY", c.worldOffsetY);
    field("worldOffsetYRatio", c.worldOffsetYRatio);
    field("fixedColor", c.fixedColor);
    field("hueOffsetDeg", c.hueOffsetDeg);
    field("lightnessOffset", c.lightnessOffset);
    field("opacityScale", c.opacityScale);
    field("triangleFan", c.triangleFan);
    field("yarnPeriodBrushSizes", c.yarnPeriodBrushSizes);
    field("yarnAmplitudeRatio", c.yarnAmplitudeRatio);
    field("role", Ranged{ c.role, CoatRole::Structure });
    field("blendMode", Ranged{ c.blendMode, CoatBlendMode::MaxUnion });
    field("emissionMode", Ranged{ c.emissionMode, CoatEmissionMode::PaintDrips });
    field("particleOrientation", Ranged{ c.particleOrientation, ParticleOrientation::NormalHangDown });
    field("colorMode", Ranged{ c.colorMode, CoatColorMode::InvertBase });
    field("nib.shape", Ranged{ c.nib.shape, NibShape::Custom });
    field("nib.aspectRatio", c.nib.aspectRatio);
    field("nib.angleRad", c.nib.angleRad);
    field("nib.followPath", c.nib.followPath);
    field("nib.roundness", c.nib.roundness);
    field("nib.customId", c.nib.customId);
}

template <typename F, typename M>
void ModulatorFields(F&& field, M& m) {
    field("source", Ranged{ m.source, ModulatorSource::InkFlow });
    field("waveform", Ranged{ m.waveform, ModulatorWaveform::TravelingWaveJelly });
    field("target", Ranged{ m.target, ModulatorTarget::OpacityScale });
    field("frequency", m.frequency);
    field("periodInBrushSizes", m.periodInBrushSizes);
    field("phase", m.phase);
    field("amplitude", m.amplitude);
    field("amplitudeRatio", m.amplitudeRatio);
    field("bias", m.bias);
    field("seed", m.seed);
}

struct Writer {
    std::ostringstream& out;

    void operator()(const char* key, const std::string& v) const {
        out << key << '=';
        for (const char ch : v) {
            if (ch == '\\') out << "\\\\";
            else if (ch == '\n') out << "\\n";
            else if (ch == '\r') out << "\\r";
            else out << ch;
        }
        out << '\n';
    }
    void operator()(const char* key, const ColorRgba& v) const {
        out << key << '=' << int(v.r) << ' ' << int(v.g) << ' ' << int(v.b) << ' ' << int(v.a) << '\n';
    }
    template <typename E>
    void operator()(const char* key, Ranged<E> v) const {
        out << key << '=' << static_cast<int>(v.value) << '\n';
    }
    template <typename T>
        requires std::is_arithmetic_v<T>
    void operator()(const char* key, const T& v) const {
        out << key << '=' << v << '\n';
    }
};

/** Fills whichever field has this key; the rest are left alone. */
struct Reader {
    std::string_view key;
    const std::string& value;

    template <typename T>
    static bool Number(const std::string& text, T& v) {
        std::istringstream in(text);
        in.imbue(std::locale::classic()); // "1.5", whatever the application's locale is
        T parsed{};
        if (!(in >> parsed)) return false;
        v = parsed;
        return true;
    }

    void operator()(const char* name, std::string& v) const {
        if (key != name) return;
        v.clear();
        for (size_t i = 0; i < value.size(); ++i) {
            if (value[i] == '\\' && i + 1 < value.size()) {
                const char next = value[++i];
                v += next == 'n' ? '\n' : next == 'r' ? '\r' : next;
            } else {
                v += value[i];
            }
        }
    }
    void operator()(const char* name, ColorRgba& v) const {
        if (key != name) return;
        std::istringstream in(value);
        int r = 0, g = 0, b = 0, a = 0;
        if (in >> r >> g >> b >> a) {
            v = ColorRgba(static_cast<uint8_t>(r), static_cast<uint8_t>(g),
                          static_cast<uint8_t>(b), static_cast<uint8_t>(a));
        }
    }
    template <typename E>
    void operator()(const char* name, Ranged<E> v) const {
        int n = 0;
        if (key == name && Number(value, n) && n >= 0 && n <= static_cast<int>(v.last)) v.value = static_cast<E>(n);
    }
    template <typename T>
        requires std::is_arithmetic_v<T>
    void operator()(const char* name, T& v) const {
        if (key == name) Number(value, v);
    }
};

} // namespace

std::string SerializeBrush(const Brush& brush) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(9); // floats come back bit for bit
    out << kHeader << '\n';
    const Writer write{ out };
    BrushFields(write, brush);
    for (const BrushCoatSpec& coat : brush.coats) {
        out << "[coat]\n";
        CoatFields(write, coat);
        for (const BrushModulator& mod : coat.modulators) {
            out << "[modulator]\n";
            ModulatorFields(write, mod);
        }
    }
    return out.str();
}

std::optional<Brush> ParseBrush(std::string_view text) {
    Brush brush;
    enum class Section { Brush, Coat, Modulator } section = Section::Brush;
    bool headerSeen = false;

    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);

        if (!headerSeen) {
            if (line != kHeader) return std::nullopt;
            headerSeen = true;
        } else if (line == "[coat]") {
            if (brush.coats.size() >= kMaxItems) return std::nullopt;
            brush.coats.emplace_back();
            section = Section::Coat;
        } else if (line == "[modulator]") {
            if (brush.coats.empty() || brush.coats.back().modulators.size() >= kMaxItems) return std::nullopt;
            brush.coats.back().modulators.emplace_back();
            section = Section::Modulator;
        } else if (const size_t equals = line.find('='); equals != std::string_view::npos) {
            const std::string value(line.substr(equals + 1));
            const Reader read{ line.substr(0, equals), value };
            if (section == Section::Brush) BrushFields(read, brush);
            else if (section == Section::Coat) CoatFields(read, brush.coats.back());
            else ModulatorFields(read, brush.coats.back().modulators.back());
        }
    }
    if (!headerSeen) return std::nullopt;
    return brush;
}

} // namespace Folio
