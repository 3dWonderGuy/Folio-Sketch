// Behaviour lock for refactoring: draws fixed input through the library and compares a numeric
// summary of everything it produces with test/golden_values.txt.
//
//   folio_golden_tests <file>            compare (exit 1 on any difference)
//   folio_golden_tests <file> --record   rewrite the file, only for an intended behaviour change
//
// Values depend on the compiler's floating point, so record and compare on the same machine.

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "core/ink_config.hpp"
#include "core/ink_stroke_data.hpp"
#include "core/shape_geometry.hpp"
#include "core/stroke_collision.hpp"
#include "engine/brush/brush_presets.hpp"
#include "engine/brush/brush_serialization.hpp"
#include "engine/effects/snow_simulation.hpp"
#include "engine/ink_engine.hpp"
#include "engine/post_processing/shape_recognizer.hpp"
#include "engine/post_processing/stroke_post_processor.hpp"
#include "engine/stylus_dynamics.hpp"
#include "pipelines/capsule/ink_capsule.hpp"
#include "pipelines/fill/ink_fill.hpp"
#include "pipelines/fill/region_fill.hpp"
#include "pipelines/raster/ink_raster.hpp"
#include "pipelines/vector/ink_generator.hpp"

namespace {

using Folio::StrokePoint;

std::map<std::string, double> g_values;

// Count, plain sum and position-weighted sum: changes in size, value or order all show up.
void Record(const std::string& key, const std::vector<double>& numbers) {
    double sum = 0.0, weighted = 0.0;
    for (size_t i = 0; i < numbers.size(); ++i) {
        sum += numbers[i];
        weighted += numbers[i] * static_cast<double>(i + 1) / static_cast<double>(numbers.size());
    }
    g_values[key + ".count"] = static_cast<double>(numbers.size());
    g_values[key + ".sum"] = sum;
    g_values[key + ".order"] = weighted;
}

void Channels(std::vector<double>& out, uint32_t packed) {
    for (int shift = 0; shift < 32; shift += 8) out.push_back((packed >> shift) & 0xFF);
}

void RecordPoints(const std::string& key, const std::vector<StrokePoint>& points) {
    std::vector<double> n;
    for (const auto& p : points) n.insert(n.end(), {p.x, p.y, p.r});
    Record(key, n);
}

void RecordCapsules(const std::string& key, std::span<const Folio::CapsuleInstance> capsules) {
    std::vector<double> n;
    for (const auto& c : capsules) {
        n.insert(n.end(), {c.pointA.x, c.pointA.y, c.pointB.x, c.pointB.y, c.radii.x, c.radii.y});
        Channels(n, c.colorRgba);
        Channels(n, c.colorRgbaEnd);
    }
    Record(key, n);
}

void RecordPolygon(const std::string& key, const std::vector<Folio::Point2D>& polygon) {
    std::vector<double> n;
    for (const auto& p : polygon) n.insert(n.end(), {p.x, p.y});
    Record(key, n);
}

void RecordText(const std::string& key, const std::string& text) {
    std::vector<double> n(text.begin(), text.end());
    Record(key, n);
}

void RecordShape(const std::string& key, const Folio::ShapeDefinition& s) {
    Record(key, {static_cast<double>(s.kind), s.center.x, s.center.y, s.width, s.height,
                 s.rotationRad, static_cast<double>(s.sides), s.innerRatio});
}

// Pen paths in mm, sampled every 4 ms.
struct Sample {
    double x, y;
    float pressure;
};

std::vector<Sample> Wave() {
    std::vector<Sample> s;
    for (int i = 0; i <= 120; ++i) {
        const double t = i / 120.0;
        s.push_back({20 + 90 * t, 40 + 12 * std::sin(t * 9), static_cast<float>(0.3 + 0.6 * std::sin(t * 3.1))});
    }
    return s;
}

std::vector<Sample> Flick() {
    std::vector<Sample> s;
    for (int i = 0; i <= 40; ++i) {
        const double t = i / 40.0;
        s.push_back({10 + 150 * t * t, 10 + 60 * t * t * t, 0.8f});
    }
    return s;
}

std::vector<Sample> Loop(int corners) {
    // corners == 0 draws a circle, otherwise a regular polygon
    std::vector<Sample> s;
    constexpr double kTau = 6.283185307179586;
    for (int i = 0; i <= 120; ++i) {
        double a = kTau * i / 120.0, radius = 25.0;
        if (corners > 0) {
            const double sector = kTau / corners;
            radius *= std::cos(sector / 2) / std::cos(std::fmod(a, sector) - sector / 2);
        }
        s.push_back({60 + radius * std::cos(a), 60 + radius * std::sin(a), 0.7f});
    }
    return s;
}

Folio::FinishedStrokeData Draw(const std::vector<Sample>& path, const Folio::Brush& style) {
    Folio::InkEngine engine;
    Folio::InkingConfig config = engine.GetConfig();
    config.postProcessing.keepRawPoints = true;  // The line before the clean-up is recorded too
    config.postProcessing.enableSimplification = false;  // Compare every point
    // The widths were recorded without the thin start
    config.dynamics.startTaperWidths = config.dynamics.startTaperMs = 0.0f;
    engine.SetConfig(config);
    engine.BeginStroke(path[0].x, path[0].y, path[0].pressure, 0.0, style);
    for (size_t i = 1; i < path.size(); ++i) {
        engine.AppendPoint(path[i].x, path[i].y, path[i].pressure, 0.004 * static_cast<double>(i));
        if (i == path.size() / 2) {
            RecordPoints("live.points." + std::to_string(path.size()), engine.GetLiveModeledPoints());
            RecordCapsules("live.capsules." + std::to_string(path.size()), engine.LiveCapsuleSpan());
            RecordPoints("live.predicted." + std::to_string(path.size()), engine.GetPredictedPoints());
        }
    }
    return engine.FinishStroke();
}

void RecordMaterial(const std::string& key, const Folio::SurfaceMaterial& m) {
    Record(key, {static_cast<double>(m.pattern), m.toothDepth, m.toothScaleMm, m.absorbency,
                 m.surfaceDrag});
}

void RecordPresets() {
    using M = Folio::SurfaceMaterial;
    RecordMaterial("material.default", M{});
    RecordMaterial("material.smooth", M::SmoothPaper());
    RecordMaterial("material.sketchbook", M::SketchbookFine());
    RecordMaterial("material.watercolor", M::ColdPressWatercolor());
    RecordMaterial("material.pastel", M::RoughPastel());
    RecordMaterial("material.oil", M::OilCanvasWeave());
    RecordMaterial("material.concrete", M::ConcreteWall());
}

void RunAll() {
    RecordPresets();

    const Folio::Brush style;
    const Folio::ColorRgba ink(24, 26, 32, 255);

    std::vector<Folio::FinishedStrokeData> strokes;
    for (const auto& path : {Wave(), Flick(), Loop(0)}) strokes.push_back(Draw(path, style));
    for (size_t i = 0; i < strokes.size(); ++i) {
        const std::string key = "stroke" + std::to_string(i);
        RecordPoints(key + ".raw", strokes[i].rawModeledPoints);
        RecordPoints(key + ".points", strokes[i].modeledPoints);
        const auto outline = Folio::InkEngine::BuildBrushOutline(strokes[i].modeledPoints, Folio::Brush{});
        RecordText(key + ".outline", outline.toSvgPath());
    }

    // Every line pattern
    for (int p = 0; p <= static_cast<int>(Folio::StrokePattern::Custom); ++p) {
        const auto pattern = static_cast<Folio::StrokePattern>(p);
        std::vector<Folio::CapsuleInstance> capsules;
        Folio::Brush line;
        line.pattern = pattern;
        line.color = ink;
        line.widthMm = 2.5f;
        Folio::InkEngine::BuildBrushCapsules(strokes[0].modeledPoints, line, 0.0, capsules);
        RecordCapsules("pattern" + std::to_string(p), capsules);
        const auto outline = Folio::InkEngine::BuildBrushOutline(strokes[0].modeledPoints, line);
        RecordText("pattern" + std::to_string(p) + ".outline", outline.toSvgPath());
    }

    // Every built-in brush
    for (const auto& recipe : Folio::InkEngine::GetBuiltInBrushPresets()) {
        const std::string key = "brush." + std::string(recipe.name);
        Folio::Brush pen = recipe;
        pen.widthMm = 3.0f;
        pen.color = ink;
        for (size_t i = 0; i < 2; ++i) {
            std::vector<Folio::CapsuleInstance> capsules;
            std::vector<uint32_t> coatEnds;
            Folio::InkEngine::BuildBrushCapsules(strokes[i].modeledPoints, pen, 10.0,
                                                 capsules, 1.0, &coatEnds);
            RecordCapsules(key + std::to_string(i), capsules);
            Record(key + std::to_string(i) + ".coats",
                   std::vector<double>(coatEnds.begin(), coatEnds.end()));
        }
        const auto box = Folio::InkEngine::ComputeBrushBounds(strokes[0].modeledPoints, pen);
        Record(key + ".bounds", {box.x0, box.y0, box.x1, box.y1});
        RecordText(key + ".outline",
                   Folio::InkEngine::BuildBrushOutline(strokes[0].modeledPoints, pen).toSvgPath());
        RecordText(key + ".saved", Folio::InkEngine::SaveBrush(recipe));
    }

    // Every experimental raster brush
    for (int p = 0; p < static_cast<int>(Folio::ProBrushPreset::Custom); ++p) {
        const auto config = Folio::RasterDabBuilder::GetProBrushPreset(static_cast<Folio::ProBrushPreset>(p));
        std::vector<Folio::RasterDabInstance> dabs;
        Folio::InkEngine::BuildStrokeRasterDabs(strokes[0].modeledPoints, ink, config, dabs);
        std::vector<double> n;
        for (const auto& d : dabs) {
            n.insert(n.end(), {d.center.x, d.center.y, d.radius, d.angleRad, d.hardness, d.grainDepth});
            Channels(n, d.colorRgba);
        }
        Record("raster" + std::to_string(p), n);
    }

    // Recognition of rough shapes
    for (const int corners : {0, 3, 4, 5, 6}) {
        const auto stroke = Draw(Loop(corners), style);
        const auto result = Folio::InkEngine::RecognizeShape(stroke.modeledPoints, Folio::InkingConfig{});
        const std::string key = "recognize" + std::to_string(corners);
        g_values[key + ".type"] = static_cast<double>(result.type);
        g_values[key + ".confidence"] = result.confidence;
        RecordShape(key + ".shape", result.shape);
        RecordPoints(key + ".points", result.syntheticPoints);
    }

    // Every shape kind, and every fill of a star
    for (int k = 1; k < static_cast<int>(Folio::ShapeKind::Custom); ++k) {
        Folio::ShapeDefinition shape;
        shape.kind = static_cast<Folio::ShapeKind>(k);
        shape.center = {50, 50};
        shape.width = 40;
        shape.height = 30;
        shape.rotationRad = 0.4;
        const auto outline = Folio::BuildOutline(shape);
        RecordPolygon("shape" + std::to_string(k), outline);
        if (shape.kind != Folio::ShapeKind::Star) continue;
        for (int t = 1; t <= static_cast<int>(Folio::InfillType::RadialGradient); ++t) {
            Folio::InfillStyle infill;
            infill.type = static_cast<Folio::InfillType>(t);
            Folio::FillGeometry geometry;
            Folio::BuildFill(outline, infill, geometry, 0.1);
            std::vector<double> n;
            for (const auto& v : geometry.mesh.vertices) {
                n.insert(n.end(), {v.x, v.y});
                Channels(n, v.colorRgba);
            }
            Record("fill" + std::to_string(t) + ".vertices", n);
            Record("fill" + std::to_string(t) + ".indices",
                   std::vector<double>(geometry.mesh.indices.begin(), geometry.mesh.indices.end()));
            RecordCapsules("fill" + std::to_string(t) + ".lines", geometry.lines);
        }
    }

    // Paint bucket in a triangle of three lines
    const std::vector<Folio::FillBarrier> barriers{
        {{0, 0}, {60, 0}, 1.0, 1}, {{60, 0}, {30, 50}, 1.0, 2}, {{30, 50}, {0, 0}, 1.0, 3}};
    const auto region = Folio::FindFillRegion(barriers, {30, 15});
    g_values["region.status"] = static_cast<double>(region.status);
    g_values["region.area"] = region.areaMm2;
    RecordPolygon("region.outline", region.outline);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: folio_golden_tests <values file> [--record]\n";
        return 2;
    }
    RunAll();

    if (argc > 2 && std::string(argv[2]) == "--record") {
        std::ofstream out(argv[1]);
        out.precision(12);
        for (const auto& [key, value] : g_values) out << value << ' ' << key << '\n';
        std::cout << "Recorded " << g_values.size() << " values\n";
        return out ? 0 : 1;
    }

    std::ifstream in(argv[1]);
    std::map<std::string, double> expected;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream stream(line);
        double value = 0.0;
        std::string key;
        stream >> value >> std::ws;
        std::getline(stream, key);
        expected[key] = value;
    }

    int differences = 0;
    const auto report = [&](const std::string& text) {
        if (++differences <= 20) std::cerr << "  " << text << '\n';
    };
    for (const auto& [key, value] : expected) {
        const auto found = g_values.find(key);
        if (found == g_values.end()) {
            report("missing: " + key);
        } else if (std::abs(found->second - value) > 1e-3 + 1e-6 * std::abs(value)) {
            report(key + ": expected " + std::to_string(value) + ", got " + std::to_string(found->second));
        }
    }
    for (const auto& [key, value] : g_values) {
        if (!expected.count(key)) report("new: " + key);
    }
    std::cout << expected.size() << " recorded values, " << differences << " differences\n";
    return differences == 0 && !expected.empty() ? 0 : 1;
}
