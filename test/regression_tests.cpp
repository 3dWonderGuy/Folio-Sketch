// The checks below are asserts, which release builds (CI included) would otherwise compile out.
#undef NDEBUG

#include "pipelines/fill/ink_fill.hpp"
#include "core/ink_stroke_data.hpp"
#include "core/stroke_collision.hpp"
#include "engine/brush/brush_modulator.hpp"
#include "engine/ink_engine.hpp"
#include "engine/brush/brush_presets.hpp"
#include "engine/effects/snow_simulation.hpp"
#include "pipelines/fill/region_fill.hpp"
#include "pipelines/raster/ink_raster.hpp"
#include "engine/post_processing/shape_recognizer.hpp"
#include "engine/post_processing/stroke_post_processor.hpp"
#include <iostream>
#include <numbers>
#include <set>
#include <tuple>
#include <cassert>
#include <cstring>
#include <cmath>

// A built-in brush in a given colour and width
static Folio::Brush Pen(Folio::Brush brush, Folio::ColorRgba color, float widthMm) {
    brush.color = color;
    brush.widthMm = widthMm;
    return brush;
}

int main() {
    std::cout << "[Folio-Sketch Tests] Starting regression test suite..." << std::endl;

    // Test 1: ColorRgba and StrokePoint primitives
    {
        Folio::ColorRgba color(255, 0, 0, 255);
        assert(color.r == 255 && color.g == 0 && color.b == 0 && color.a == 255);

        Folio::StrokePoint pt(10.0, 20.0, 1.5f, 0.8f);
        assert(pt.x == 10.0 && pt.y == 20.0 && pt.r == 1.5f);

        Folio::Point2D p2d = pt;
        assert(p2d.x == 10.0 && p2d.y == 20.0);
        std::cout << "  ✓ Test 1 Passed: Core primitives and conversions intact." << std::endl;
    }

    // Test 2: Shape Recognizer Line Fit Test
    {
        std::vector<Folio::StrokePoint> straightLine;
        for (int i = 0; i <= 20; ++i) {
            straightLine.emplace_back(static_cast<double>(i * 5), 0.0, 1.0f);
        }

        Folio::InkingConfig config;
        auto result = Folio::ShapeRecognizer::ClassifyAndFit(straightLine, config);
        assert(result.type == Folio::RecognizedShapeType::Line);
        assert(!result.syntheticPoints.empty());
        std::cout << "  ✓ Test 2 Passed: Shape Recognizer correctly identified straight line." << std::endl;
    }

    // Test 3: Shape Recognizer Circle Fit Test
    {
        std::vector<Folio::StrokePoint> circlePoints;
        const double radius = 50.0;
        const double cx = 100.0;
        const double cy = 100.0;
        for (int i = 0; i < 36; ++i) {
            double angle = static_cast<double>(i) * (2.0 * 3.141592653589793 / 36.0);
            circlePoints.emplace_back(cx + radius * std::cos(angle), cy + radius * std::sin(angle), 1.0f);
        }
        // Close loop
        circlePoints.push_back(circlePoints.front());

        Folio::InkingConfig config;
        auto result = Folio::ShapeRecognizer::ClassifyAndFit(circlePoints, config);
        assert(result.type == Folio::RecognizedShapeType::Circle || result.type == Folio::RecognizedShapeType::Ellipse);
        assert(result.isClosed);
        std::cout << "  ✓ Test 3 Passed: Shape Recognizer correctly identified circle." << std::endl;
    }

    // Test 4: Stroke Collision Engine Tests
    {
        std::vector<Folio::Segment1D> segments;
        Folio::Segment1D seg;
        seg.p0 = Folio::Point2D{ 0.0, 0.0 };
        seg.p1 = Folio::Point2D{ 100.0, 0.0 };
        seg.width = 2.0f;
        segments.push_back(seg);

        // Hit test directly on the line at (50, 0)
        auto hit = Folio::StrokeCollisionEngine::HitTestStroke(segments, 50.0, 0.0, 1.0);
        assert(hit.hit);

        // Hit test far away from the line at (50, 50)
        auto miss = Folio::StrokeCollisionEngine::HitTestStroke(segments, 50.0, 50.0, 1.0);
        assert(!miss.hit);
        std::cout << "  ✓ Test 4 Passed: Stroke collision engine hit-testing verified." << std::endl;
    }

    // Hold to snap: a resting pen turns a drawn square into its corners
    {
        Folio::InkEngine engine;
        Folio::Brush style;
        engine.BeginStroke(0.0, 0.0, 0.5f, 1.0, style);
        const double corners[5][2] = { { 0, 0 }, { 40, 0 }, { 40, 40 }, { 0, 40 }, { 0, 0 } };
        double time = 1.0;
        for (int side = 0; side < 4; ++side) {
            for (int i = 1; i <= 60; ++i) {
                const double t = i / 60.0;
                time += 1.0 / 240.0;
                engine.AppendPoint(corners[side][0] + t * (corners[side + 1][0] - corners[side][0]),
                                   corners[side][1] + t * (corners[side + 1][1] - corners[side][1]), 0.5f, time);
            }
        }
        assert(engine.UpdateHoldToSnap(time + 0.1) < 1.0f);
        assert(!engine.IsStrokeSnapped());
        (void)engine.UpdateHoldToSnap(time + 1.0);
        assert(engine.IsStrokeSnapped());
        // After the snap, dragging resizes and rotates about the centre
        const Folio::ShapeDefinition before = engine.GetSnappedShape();
        const auto pen = before.center;
        engine.AppendPoint(2.0 * 0.0 - pen.x, 2.0 * 0.0 - pen.y, 0.5f, time + 1.1); // twice as far from the centre
        const Folio::ShapeDefinition after = engine.GetSnappedShape();
        assert(after.width > 1.5 * before.width);
        const auto finished = engine.FinishStroke();
        assert(finished.modeledPoints.size() == 5);
        assert(finished.shape.kind == Folio::ShapeKind::Rectangle);
        std::cout << "  ✓ Hold-to-snap: square reduced to 5 points." << std::endl;
    }

    // Shapes keep their size through rotate and scale
    {
        Folio::ShapeDefinition s;
        s.kind = Folio::ShapeKind::Rectangle;
        s.center = {10.0, 10.0};
        s.width = 40.0;
        s.height = 20.0;
        Folio::Point2D lo, hi;
        Folio::RotateShape(s, 3.14159265358979 / 2.0);
        Folio::ScaleShape(s, 2.0, 2.0);
        Folio::ShapeBounds(s, lo, hi);
        assert(std::abs((hi.x - lo.x) - 40.0) < 1e-6 && std::abs((hi.y - lo.y) - 80.0) < 1e-6);

        s.kind = Folio::ShapeKind::Star;
        const auto star = Folio::BuildOutline(s);
        assert(star.size() == 10);
        const auto again = Folio::BuildOutline(Folio::ShapeFromPolygon(Folio::ShapeKind::Star, star, s.rotationRad));
        for (size_t i = 0; i < star.size(); ++i) assert(std::hypot(star[i].x - again[i].x, star[i].y - again[i].y) < 1e-6);
        std::cout << "  ✓ Shapes: rotate, scale and rebuild from a polygon agree." << std::endl;
    }

    // Fill triangles cover exactly the enclosed area, also when concave or self-crossing
    {
        using Folio::Point2D;
        const std::vector<Point2D> ell{{0, 0}, {20, 0}, {20, 10}, {10, 10}, {10, 20}, {0, 20}};
        assert(std::abs(Folio::FillArea(ell) - 300.0) < 1e-3);
        const std::vector<Point2D> bowtie{{0, 0}, {10, 10}, {10, 0}, {0, 10}};
        assert(std::abs(Folio::FillArea(bowtie) - 50.0) < 1e-3);
        std::vector<Point2D> pentagram;
        for (int i = 0; i < 5; ++i) {
            const double a = 4.0 * 3.14159265358979 * i / 5.0;
            pentagram.push_back({10.0 * std::cos(a), 10.0 * std::sin(a)});
        }
        assert(Folio::PointInFill(pentagram, {0, 0}, Folio::FillRule::NonZero));
        assert(!Folio::PointInFill(pentagram, {0, 0}, Folio::FillRule::EvenOdd));
        assert(Folio::FillArea(pentagram) > Folio::FillArea(pentagram, Folio::FillRule::EvenOdd) + 1.0);

        Folio::FillMesh mesh;
        assert(Folio::TessellateFill(ell, Folio::FillRule::NonZero, 0xFF0000FFu, mesh, 0.25));
        for (const auto& v : mesh.vertices) {
            // The feather only ever grows outwards
            if (v.colorRgba == 0u) assert(!Folio::PointInFill(ell, {v.x, v.y}));
        }

        const auto stroke = [](std::initializer_list<Point2D> pts) {
            std::vector<Folio::StrokePoint> out;
            for (const auto& p : pts) out.emplace_back(p.x, p.y, 0.5f);
            return out;
        };
        std::vector<Point2D> loop;
        assert(Folio::FindFillLoop(stroke({{0, 0}, {20, 0}, {20, 20}, {0, 20}, {0, 0.5}}), 1.0, loop));
        assert(std::abs(Folio::FillArea(loop) - 400.0) < 10.0);
        // Crossing with tails on both sides: only the loop remains
        assert(Folio::FindFillLoop(stroke({{-5, 0}, {20, 0}, {20, 20}, {0, 20}, {0, -5}}), 1.0, loop));
        assert(std::abs(Folio::FillArea(loop) - 400.0) < 1e-3);
        // An end stopping just short of the stroke
        assert(Folio::FindFillLoop(stroke({{0, -15}, {0, 0}, {20, 0}, {20, 20}, {0, 20}, {0, 0.6}}), 1.0, loop));
        assert(std::abs(Folio::FillArea(loop) - 400.0) < 10.0);
        // Open, straight back and forth, and tiny strokes give nothing
        assert(!Folio::FindFillLoop(stroke({{0, 0}, {20, 0}, {20, 20}}), 1.0, loop));
        assert(!Folio::FindFillLoop(stroke({{0, 0}, {30, 0}, {0, 0}}), 1.0, loop));
        assert(!Folio::FindFillLoop(stroke({{0, 0}, {1, 0}, {1, 1}, {0, 0}}), 1.0, loop));
        std::cout << "  ✓ Fill: triangulation and closed-loop detection." << std::endl;
    }

    // Fill styles stay inside the outline; line patterns leave gaps
    {
        using Folio::Point2D;
        const std::vector<Point2D> ell{{0, 0}, {30, 0}, {30, 14}, {14, 14}, {14, 30}, {0, 30}};
        Folio::InfillStyle style;
        Folio::FillGeometry geometry;
        for (int type = 1; type <= static_cast<int>(Folio::InfillType::RadialGradient); ++type) {
            style.type = static_cast<Folio::InfillType>(type);
            assert(Folio::BuildFill(ell, style, geometry));
            assert(!geometry.mesh.indices.empty() || !geometry.lines.empty());
            for (const auto& line : geometry.lines) {
                const Point2D mid{0.5 * (line.pointA.x + line.pointB.x), 0.5 * (line.pointA.y + line.pointB.y)};
                assert(Folio::PointInFill(ell, mid));
            }
            for (const auto& v : geometry.mesh.vertices) {
                assert(v.x >= -1e-3f && v.x <= 30.001f && v.y >= -1e-3f && v.y <= 30.001f);
            }
        }

        std::vector<Folio::StrokePoint> line;
        for (int i = 0; i <= 100; ++i) line.emplace_back(i, 0.0, 0.5f);
        const auto inked = [&](Folio::StrokePattern pattern) {
            std::vector<Folio::CapsuleInstance> capsules;
            Folio::Brush pen;
            pen.pattern = pattern;
            pen.color = Folio::ColorRgba{0, 0, 0, 255};
            pen.widthMm = 1.0f;
            Folio::InkEngine::BuildBrushCapsules(line, pen, 0.0, capsules);
            double length = 0.0;
            for (const auto& c : capsules) length += std::hypot(c.pointB.x - c.pointA.x, c.pointB.y - c.pointA.y);
            return std::pair<size_t, double>{capsules.size(), length};
        };
        assert(std::abs(inked(Folio::StrokePattern::Solid).second - 100.0) < 1e-3);
        const auto dashed = inked(Folio::StrokePattern::Dashed); // 4 mm on, 2.25 mm off
        assert(dashed.second > 55.0 && dashed.second < 75.0);
        const auto dotted = inked(Folio::StrokePattern::Dotted); // a dot every 2.2 mm
        assert(dotted.second < 1e-6 && dotted.first == 46);
        const auto dashDot = inked(Folio::StrokePattern::DashDot);
        assert(dashDot.second > 40.0 && dashDot.second < dashed.second);
        std::cout << "  ✓ Fill styles and line patterns." << std::endl;
    }

    // Speed thinning: writing speed keeps full width, a fast stroke thins
    {
        const auto tipRadius = [](double speedMmPerSec) {
            Folio::InkingConfig config;
            config.dynamics.useVelocity = true;
            config.prediction.enable = false;
            Folio::InkEngine engine;
            engine.SetConfig(config);

            Folio::Brush style;
            style.widthMm = 1.0f;
            style.usePressure = false;
            style.useVelocity = true;
            engine.BeginStroke(0.0, 0.0, 0.5f, 1.0, style);
            for (int i = 1; i <= 120; ++i) {
                const double t = i / 240.0;
                engine.AppendPoint(speedMmPerSec * t, 0.0, 0.5f, 1.0 + t);
            }
            return engine.FinishStroke().modeledPoints.back().r;
        };

        assert(std::abs(tipRadius(30.0) - 0.5f) < 1e-3f);
        assert(tipRadius(500.0) < 0.3f);
        std::cout << "  ✓ Speed thinning: slow strokes unchanged, fast strokes thinned." << std::endl;
    }

    // A pause mid-stroke: its length must not change the ink, so the tip never settles and hooks
    {
        const auto turn = [](double pauseSec, bool samplesWhileResting) {
            Folio::InkingConfig config;
            config.prediction.enable = false;
            Folio::InkEngine engine;
            engine.SetConfig(config);
            engine.BeginStroke(0.0, 0.0, 0.5f, 1.0, Folio::Brush{});
            double t = 1.0, x = 0.0;
            for (int i = 0; i < 20; ++i) engine.AppendPoint(x += 1.0, 0.0, 0.5f, t += 0.004);
            const double resumeAt = t + pauseSec;
            while (samplesWhileResting && t + 0.004 < resumeAt - 1e-9) engine.AppendPoint(x, 0.0, 0.5f, t += 0.004);
            t = resumeAt;
            for (int i = 1; i <= 20; ++i) engine.AppendPoint(x, i * 1.0, 0.5f, t += 0.004);
            return engine.FinishStroke().modeledPoints;
        };
        for (const bool resting : {false, true}) {
            const auto shortPause = turn(0.1, resting);
            const auto longPause = turn(0.5, resting);
            assert(shortPause.size() == longPause.size());
            for (size_t i = 0; i < shortPause.size(); ++i) {
                assert(std::hypot(shortPause[i].x - longPause[i].x, shortPause[i].y - longPause[i].y) < 0.01);
            }
            assert(longPause.back().timestampSec > 1.6); // points keep the pen's clock
        }
        std::cout << "  ✓ Pen pauses: the tip does not spring back during a rest." << std::endl;
    }

    // Brushes: waves keep their shape on sparse strokes, and a flat nib does not turn with the path
    {
        const auto presets = Folio::BuiltInBrushes();
        const auto build = [&](const char* name, double toX, double toY) {
            const auto it = std::find_if(presets.begin(), presets.end(), [&](const auto& r) { return r.name == name; });
            assert(it != presets.end());
            const std::vector<Folio::StrokePoint> sparse{ { 0.0, 0.0, 1.5f, 0.8f }, { toX, toY, 1.5f, 0.8f } };
            std::vector<Folio::CapsuleInstance> out;
            Folio::InkEngine::BuildBrushCapsules(sparse, Pen(*it, Folio::ColorRgba(0, 0, 0, 255), 3.0f), 0.0, out);
            return out;
        };

        float highest = 0.0f;
        for (const auto& c : build("Lace Ribbon", 60.0, 0.0)) highest = std::max(highest, std::abs(c.pointA.y));
        assert(highest > 0.9f); // the strands swing 1.05 mm; two points alone would give a straight line

        for (const auto& [x, y] : { std::pair{ 20.0, 0.0 }, std::pair{ 0.0, 20.0 }, std::pair{ 14.0, -14.0 } }) {
            const auto nib = build("Calligraphy Chisel", x, y);
            for (size_t i = 0; i < nib.size(); ++i) {
                assert(std::abs((nib[i].pointB.x - nib[i].pointA.x) + (nib[i].pointB.y - nib[i].pointA.y)) < 1e-3f);
                if (i > 0) assert(std::hypot(nib[i].pointA.x - nib[i - 1].pointA.x, nib[i].pointA.y - nib[i - 1].pointA.y)
                                  <= nib[i].radii.x); // neighbouring stamps overlap: no gaps
            }
        }
        for (const auto& r : presets) assert(r.name != "Ballpoint Pen");

        // The fountain pen is pointed at both ends, and full in the middle
        {
            Folio::InkEngine engine;
            engine.BeginStroke(0.0, 0.0, 0.6f, 0.0, Folio::InkEngine::GetBrushPreset(Folio::BrushPreset::FountainPen));
            for (int i = 1; i <= 200; ++i) engine.AppendPoint(0.2 * i, 0.0, 0.6f, 0.004 * i);
            const auto line = engine.FinishStroke().modeledPoints;
            float fullest = 0.0f;
            for (const auto& p : line) fullest = std::max(fullest, p.r);
            assert(line.front().r < 0.3f * fullest && line.back().r < 0.3f * fullest);
            for (const auto& p : line) assert(p.x < 6.0 || p.x > 34.0 || p.r > 0.95f * fullest);
        }

        // It gets a little thinner when it is fast
        {
            const auto fullest = [](double stepMm) {
                Folio::InkEngine engine;
                engine.BeginStroke(0.0, 0.0, 0.6f, 0.0, Folio::InkEngine::GetBrushPreset(Folio::BrushPreset::FountainPen));
                for (int i = 1; i * stepMm <= 150.0; ++i) engine.AppendPoint(stepMm * i, 0.0, 0.6f, 0.004 * i);
                float r = 0.0f;
                for (const auto& p : engine.FinishStroke().modeledPoints) if (p.x > 100.0) r = std::max(r, p.r);
                return r;
            };
            const float ratio = fullest(2.0) / fullest(0.2);  // 500 mm/s and 50 mm/s
            assert(ratio > 0.7f && ratio < 0.9f);
        }

        // A pencil leaning to the right: wide going down, thin going right, only the tip when upright
        {
            const Folio::Brush pencil = Folio::InkEngine::GetBrushPreset(Folio::BrushPreset::GraphitePencil);
            const Folio::InkingConfig config;
            const auto width = [&](double toX, double toY, float tilt) {
                std::vector<Folio::StrokePoint> line{ { 0.0, 0.0, 1.0f, 0.5f, tilt }, { toX, toY, 1.0f, 0.5f, tilt } };
                std::vector<Folio::CapsuleInstance> out;
                Folio::InkEngine::BuildBrushCapsules(line, pencil, 0.0, out, 0.0, nullptr, &config);
                assert(out.size() > 40);
                float least = 1e9f, most = -1e9f;
                for (const auto& c : out) {
                    for (const auto& p : { c.pointA, c.pointB }) {
                        const float across = toX > 0.0 ? p.y : p.x;
                        least = std::min(least, across - c.radii.x);
                        most = std::max(most, across + c.radii.x);
                    }
                }
                return most - least;
            };
            const float upright = width(0.0, 20.0, 0.0f);
            assert(upright < 1.0f);
            assert(width(0.0, 20.0, 1.05f) > upright + 3.0f);
            assert(width(20.0, 0.0, 1.05f) < 1.0f);
        }

        // Every preset survives being saved and loaded, and its box and outline cover what it draws
        {
            std::vector<Folio::StrokePoint> line;
            for (int i = 0; i <= 60; ++i) line.emplace_back(2.0 * i, 8.0 * std::sin(i * 0.15), 1.25f, 0.8f, 0.0f, 0.0f, 0.01 * i);
            for (const auto& recipe : presets) {
                const std::string text = Folio::InkEngine::SaveBrush(recipe);
                const auto loaded = Folio::InkEngine::LoadBrush(text);
                assert(loaded && Folio::InkEngine::SaveBrush(*loaded) == text);
                std::vector<Folio::CapsuleInstance> before, after;
                Folio::InkEngine::BuildBrushCapsules(line, Pen(recipe, Folio::ColorRgba(20, 30, 40, 255), 2.5f), 100.0, before, 1.0);
                Folio::InkEngine::BuildBrushCapsules(line, Pen(*loaded, Folio::ColorRgba(20, 30, 40, 255), 2.5f), 100.0, after, 1.0);
                assert(before.size() == after.size());
                assert(std::memcmp(before.data(), after.data(), before.size() * sizeof(Folio::CapsuleInstance)) == 0);

                const auto box = Folio::InkEngine::ComputeBrushBounds(line, Pen(recipe, Folio::ColorRgba(0, 0, 0, 255), 2.5f));
                const auto outline = Folio::InkEngine::BuildBrushOutline(line, Pen(recipe, Folio::ColorRgba(0, 0, 0, 255), 2.5f));
                assert(!box.empty() && !outline.empty());
                const auto drawn = outline.bounds();
                assert(drawn.x0 >= box.x0 - 0.05 && drawn.x1 <= box.x1 + 0.05 && drawn.y0 >= box.y0 - 0.05 && drawn.y1 <= box.y1 + 0.05);
                assert(box.width() - drawn.width() < 0.5 && box.height() - drawn.height() < 0.5);
            }
            // A brush with its own shapes: two drawn once each, then the last one over and over
            {
                using Path = Folio::StampPath;
                const Folio::StampShape dot{{Path{{{0.0f, 0.0f, 0.1f}}}}};
                const Folio::StampShape bar{{Path{{{0.0f, 0.0f, 0.2f}, {1.0f, 0.5f, 0.3f}}}}};
                Folio::Brush brush;
                auto& coat = brush.AddStampCoat("Shapes", 1.0f, 2.0f, 0.0f);
                coat.stamps = {dot, Folio::StampShape{}, bar};
                for (const int repeatFrom : {2, 99}) { // too large means the last one
                    coat.stampRepeatFrom = repeatFrom;
                    // Straight to the right, 2 mm wide: a stamp every 4 mm, the first at 2 mm
                    std::vector<Folio::StrokePoint> path;
                    for (int i = 0; i <= 20; ++i) path.emplace_back(i, 0.0, 1.0f, 0.5f, 0.0f, 0.0f, 0.01 * i);
                    std::vector<Folio::CapsuleInstance> drawn;
                    Folio::InkEngine::BuildBrushCapsules(path, Pen(brush, Folio::ColorRgba(0, 0, 0, 255), 2.0f), 10.0, drawn, 1.0);
                    assert(drawn.size() == 4); // dot, nothing, bar, bar, bar
                    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-3f; };
                    assert(near(drawn[0].pointA.x, 2.0f) && near(drawn[0].radii.x, 0.2f));
                    assert(near(drawn[1].pointA.x, 10.0f) && near(drawn[1].pointB.x, 12.0f));
                    assert(near(drawn[1].pointB.y, 1.0f) && near(drawn[1].radii.y, 0.6f));
                    assert(near(drawn[3].pointA.x, 18.0f));
                }
                assert(!Folio::InkEngine::LoadBrush("folio-brush 1\n[path]\n"));
            }
            // The spring curve starts at 0, goes past 1 and comes to rest there. Saving keeps it.
            {
                Folio::BrushCoatSpec coat;
                coat.Bind(Folio::ModulatorSource::TimeSinceInput, Folio::ModulatorTarget::StampLength, Folio::ModulatorWaveform::SpringSettle);
                const auto at = [&](float sec) {
                    Folio::PointContext ctx;
                    ctx.timeSinceInput = sec;
                    return Folio::ModulatorEvaluator::EvaluateCoatModulators(coat, ctx).stampLength;
                };
                assert(at(0.0f) < 0.06f && at(0.31f) > 1.2f && std::abs(at(3.0f) - 1.0f) < 0.01f);
                Folio::Brush brush;
                brush.coats.push_back(coat);
                const auto loaded = Folio::InkEngine::LoadBrush(Folio::InkEngine::SaveBrush(brush));
                assert(loaded && loaded->coats[0].modulators[0].waveform == Folio::ModulatorWaveform::SpringSettle);
            }
            // Woven coats: at each place the stamp with the larger depth is drawn last, on top
            {
                Folio::Brush brush;
                for (int k = 0; k < 2; ++k) {
                    auto& coat = brush.AddStampCoat("Strand", k == 0 ? 1.0f : 2.0f, 2.0f, 0.0f);
                    coat.stamps = {Folio::StampShape::Dot()};
                    coat.weaveWithNext = k == 0;
                    // The first strand is on top at even stamps, the second at odd ones
                    coat.Bind(Folio::ModulatorSource::StampIndex, Folio::ModulatorTarget::Depth,
                              Folio::ModulatorWaveform::AlternateSwap, 0.0f, k == 0 ? 1.0f : -1.0f, 0.5f, 0.1f);
                }
                brush.AddCoat("Line", 0.5f);
                std::vector<Folio::StrokePoint> path;
                for (int i = 0; i <= 20; ++i) path.emplace_back(i, 0.0, 1.0f, 0.5f, 0.0f, 0.0f, 0.01 * i);
                std::vector<Folio::CapsuleInstance> drawn;
                std::vector<uint32_t> ends;
                Folio::InkEngine::BuildBrushCapsules(path, Pen(brush, Folio::ColorRgba(0, 0, 0, 255), 2.0f), 10.0, drawn, 1.0, &ends);
                // Five places with two stamps each, then the line, which is not woven
                assert(ends.size() == 3 && ends[0] == 10 && ends[1] == 10 && ends[2] == drawn.size() && drawn.size() > 10);
                for (size_t place = 0; place < 5; ++place) {
                    const auto& under = drawn[2 * place];
                    const auto& over = drawn[2 * place + 1];
                    assert(under.pointA.x == over.pointA.x);
                    assert((over.radii.x < under.radii.x) == (place % 2 == 0));
                }
            }
            // Text with line breaks, unknown keys, and things that are not brushes
            Folio::Brush odd;
            odd.name = "two\nlines \\ and = signs";
            assert(Folio::InkEngine::LoadBrush(Folio::InkEngine::SaveBrush(odd))->name == odd.name);
            assert(Folio::InkEngine::LoadBrush("folio-brush 1\nfuture=9\nopacity=0.5\n")->opacity == 0.5f);
            assert(!Folio::InkEngine::LoadBrush("") && !Folio::InkEngine::LoadBrush("folio-brush 2\n"));
        }

        // Every nib shape keeps to its size: 4 mm wide, 1 mm thick, held flat
        for (const auto shape : { Folio::NibShape::Oval, Folio::NibShape::Square, Folio::NibShape::Chisel }) {
            Folio::Brush nib;
            nib.usePressure = false;
            nib.AddCoat("Nib").SetNib(shape, 4.0f, 0.0f);
            const std::vector<Folio::StrokePoint> dot{ { 0.0, 0.0, 2.0f, 0.8f }, { 0.01, 0.0, 2.0f, 0.8f } };
            std::vector<Folio::CapsuleInstance> stamp;
            Folio::InkEngine::BuildBrushCapsules(dot, Pen(nib, Folio::ColorRgba(0, 0, 0, 255), 4.0f), 0.0, stamp);
            float wide = 0.0f, tall = 0.0f;
            for (const auto& cap : stamp) {
                wide = std::max({ wide, std::abs(cap.pointA.x) + cap.radii.x, std::abs(cap.pointB.x) + cap.radii.y });
                tall = std::max({ tall, std::abs(cap.pointA.y) + cap.radii.x, std::abs(cap.pointB.y) + cap.radii.y });
            }
            assert(std::abs(wide - 2.0f) < 0.05f && std::abs(tall - 0.5f) < 0.05f);
        }

        // Each coat reports where it ends, so a see-through one can be layered by itself
        const auto shadow = std::find_if(presets.begin(), presets.end(), [](const auto& r) { return r.name == "3D Drop Shadow"; });
        const std::vector<Folio::StrokePoint> line{ { 0.0, 0.0, 1.5f, 0.8f }, { 10.0, 0.0, 1.5f, 0.8f } };
        std::vector<Folio::CapsuleInstance> out;
        std::vector<uint32_t> ends;
        Folio::InkEngine::BuildBrushCapsules(line, Pen(*shadow, Folio::ColorRgba(0, 0, 0, 255), 3.0f), 0.0, out, 0.0, &ends);
        assert(ends.size() == shadow->coats.size() && ends.back() == out.size());
        assert((out.front().colorRgba >> 24) < 255u && (out.back().colorRgba >> 24) == 255u);
        std::cout << "  ✓ Brushes: waves on sparse strokes, flat nib, preset list." << std::endl;
    }

    // Snow: lands on ink, vanishes over nothing, falls again when the ink goes
    {
        const std::vector<Folio::StrokePoint> cloud{ { 0.0, 0.0, 1.0f, 0.8f }, { 100.0, 0.0, 1.0f, 0.8f } };
        Folio::SnowSimulation snow;
        snow.settings.maxFallMm = 80.0f;
        const auto scene = [&](bool ground) {
            snow.BeginScene();
            snow.AddCloud(cloud, 3.0f);
            if (ground) snow.AddSolid({ -10.0, 40.0 }, { 110.0, 40.0 }, 1.0f);
            snow.EndScene();
        };
        const auto run = [&](double seconds) { for (double t = 0.0; t < seconds; t += 0.05) snow.Step(0.05); };
        std::vector<Folio::CapsuleInstance> flakes;

        scene(false);
        run(20.0);
        snow.BuildInstances(flakes);
        assert(snow.SettledCount() == 0 && snow.FallingCount() > 50);
        for (const auto& f : flakes) assert(f.pointA.y < 3.0f + 80.0f + 1.0f);

        scene(true);
        run(60.0);
        snow.BuildInstances(flakes, false);
        assert(snow.SettledCount() > 100);
        float highest = 40.0f;
        for (const auto& f : flakes) {
            assert(f.pointA.y < 40.0f);
            highest = std::min(highest, f.pointA.y);
        }
        assert(highest > 40.0f - 2.0f - snow.settings.maxPileMm); // heaps stop at the depth limit

        // Heavy snow, so flakes often arrive where another one is just settling
        snow.settings.flakesPerSecPer100Mm = 400.0f;
        for (int frame = 0; frame < 200; ++frame) {
            run(0.1);
            snow.BuildInstances(flakes); // flakes in the air as well
            for (const auto& f : flakes) assert(f.pointA.y < 40.0f); // nothing leaks through the ink
        }

        const size_t settled = snow.SettledCount();
        scene(false);
        assert(snow.SettledCount() == 0 && snow.FallingCount() >= settled);
        std::cout << "  ✓ Snow: collects on ink, vanishes over nothing, falls when the ink is removed." << std::endl;
    }

    // Paint bucket: areas made of several strokes, small gaps, islands, unbounded space
    {
        std::vector<Folio::FillBarrier> ink;
        const auto line = [&](double x0, double y0, double x1, double y1, uint32_t id) {
            ink.push_back({ { x0, y0 }, { x1, y1 }, 0.5, id });
        };
        const auto ring = [&](double cx, double cy, double r, uint32_t id) {
            for (int i = 0; i < 48; ++i) {
                const double a = i * 0.1309, b = (i + 1) * 0.1309;
                line(cx + r * std::cos(a), cy + r * std::sin(a), cx + r * std::cos(b), cy + r * std::sin(b), id);
            }
        };
        // A 40 x 30 box of four strokes that miss each other by 1 mm at one corner
        line(0, 0, 40, 0, 1);
        line(40, 0, 40, 30, 2);
        line(40, 30, 0, 30, 3);
        line(0, 30, 0, 2, 4);
        auto area = Folio::FindFillRegion(ink, { 10, 10 });
        assert(area.status == Folio::RegionStatus::Ok && area.holes.empty());
        assert(area.areaMm2 > 1100.0 && area.areaMm2 < 1220.0);
        assert((area.sources == std::vector<uint32_t>{ 1, 2, 3, 4 }));
        assert(Folio::FindFillRegion(ink, { 60, 10 }).status == Folio::RegionStatus::Unbounded);
        assert(Folio::FindFillRegion(ink, { 10, 0 }).status == Folio::RegionStatus::OnInk);
        assert(Folio::FindFillRegion(ink, { 10, 10 }, { .maxAreaMm2 = 500.0 }).status == Folio::RegionStatus::TooBig);

        ring(30, 15, 1.5, 5); // too small to matter: painted over
        assert(Folio::FindFillRegion(ink, { 10, 10 }).holes.empty());
        ring(15, 15, 6.0, 6); // left empty
        area = Folio::FindFillRegion(ink, { 5, 5 });
        assert(area.holes.size() == 1);
        const auto shape = Folio::ShapeFromRegion(area);
        Folio::FillGeometry fill;
        assert(Folio::BuildFill(Folio::BuildOutline(shape), { .type = Folio::InfillType::Solid }, fill, 0.0,
                                Folio::BuildHoles(shape)));
        double covered = 0.0;
        for (size_t i = 0; i < fill.mesh.indices.size(); i += 3) {
            const auto &a = fill.mesh.vertices[fill.mesh.indices[i]], &b = fill.mesh.vertices[fill.mesh.indices[i + 1]],
                       &c = fill.mesh.vertices[fill.mesh.indices[i + 2]];
            covered += 0.5 * std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x));
        }
        assert(std::abs(covered - area.areaMm2) < 0.05 * area.areaMm2);

        ink.erase(ink.begin() + 1); // no right side any more
        assert(Folio::FindFillRegion(ink, { 5, 5 }).status == Folio::RegionStatus::Unbounded);
        // A 20 degree corner is filled to its tip, and a tap in a space narrower than the gap fills it
        ink.clear();
        line(0, 0, 40, 0, 1);
        line(40, 0, 40, 14.56, 2);
        line(40, 14.56, 0, 0, 3);
        area = Folio::FindFillRegion(ink, { 30, 5 });
        assert(area.status == Folio::RegionStatus::Ok);
        assert(Folio::PointInFill(area.outline, { 4.5, 0.8 }));
        ink.clear();
        line(0, 0, 30, 0, 1);
        line(30, 0, 30, 2.2, 2);
        line(30, 2.2, 0, 2.2, 3);
        line(0, 2.2, 0, 0, 4);
        area = Folio::FindFillRegion(ink, { 15, 1.1 });
        assert(area.status == Folio::RegionStatus::Ok && area.areaMm2 > 30.0);
        // No slivers where lines cross: every visible spot up to the ink is painted, at several angles
        for (const double degrees : { 15.0, 35.0, 60.0, 80.0 }) {
            for (const double radius : { 0.3, 1.2 }) {
                const double t = std::tan(degrees * 3.14159265 / 180.0);
                const std::vector<Folio::FillBarrier> cross{ { { -5, 0 }, { 45, 0 }, radius, 1 },
                                                             { { -5, -5 * t }, { 30, 30 * t }, radius, 2 },
                                                             { { 25, -5 }, { 25, 30 * t + 5 }, radius, 3 } };
                const auto wedge = Folio::FindFillRegion(cross, { 22, 11 * t });
                assert(wedge.status == Folio::RegionStatus::Ok);
                int bare = 0;
                for (double x = 0.0; x < 25.0; x += 0.1) {
                    for (double y = 0.0; y < 25.0 * t; y += 0.1) {
                        const double fromFloor = y, fromSlope = (x * t - y) / std::sqrt(1.0 + t * t), fromWall = 25.0 - x;
                        if (std::min({ fromFloor, fromSlope, fromWall }) < radius + 0.1) continue; // under ink, or too thin to see
                        bare += !Folio::PointInFill(wedge.outline, { x, y });
                    }
                }
                if (bare) std::cout << "    bare spots at " << degrees << " deg, r=" << radius << ": " << bare << std::endl;
                assert(bare == 0);
            }
        }
        std::cout << "  ✓ Paint bucket: several strokes, gaps, holes, unbounded and oversize areas." << std::endl;
    }

    // The predicted tail: available as points and as capsules, and gone when the stroke ends
    {
        Folio::InkEngine engine;
        Folio::InkingConfig config = engine.GetConfig();
        config.prediction.enable = true;
        engine.SetConfig(config);
        engine.BeginStroke(0, 0, 0.5f, 0.0, Folio::Brush{});
        for (int i = 1; i <= 40; ++i) engine.AppendPoint(i * 0.5, 0, 0.5f, i / 240.0);
        assert(engine.GetPredictedPoints().size() >= 2);
        assert(!engine.PredictedCapsuleSpan().empty());
        // The capsules follow the pen even when asked for before the points
        const float before = engine.PredictedCapsuleSpan().back().pointB.x;
        engine.AppendPoint(20.5, 0, 0.5f, 41 / 240.0);
        assert(!engine.PredictedCapsuleSpan().empty());
        const float after = engine.PredictedCapsuleSpan().back().pointB.x;
        assert(after > before);
        assert(std::abs(after - static_cast<float>(engine.GetPredictedPoints().back().x)) < 1e-3f);
        engine.HidePrediction();
        assert(engine.PredictedCapsuleSpan().empty());
        engine.AppendPoint(21, 0, 0.5f, 42 / 240.0);
        engine.FinishStroke();
        assert(engine.PredictedCapsuleSpan().empty());
        std::cout << "  ✓ Prediction: the tail is drawn while the pen is down and removed after." << std::endl;
    }

    // What a finished stroke keeps: only the final line, unless more is asked for
    {
        Folio::InkEngine engine;
        const auto draw = [&engine] {
            engine.BeginStroke(0, 0, 0.5f, 0.0, Folio::Brush{});
            for (int i = 1; i <= 200; ++i) engine.AppendPoint(i * 0.3, 0, 0.5f, i / 240.0);
            return engine.FinishStroke();
        };
        Folio::InkingConfig config = engine.GetConfig();
        assert(config.postProcessing.enableSimplification);  // On unless the app turns it off
        config.postProcessing.enableSimplification = false;
        engine.SetConfig(config);
        const auto plain = draw();
        assert(plain.modeledPoints.size() > 2 && plain.rawModeledPoints.empty());
        assert(Folio::InkEngine::BuildHitTestSegments(plain.modeledPoints).size() == plain.modeledPoints.size() - 1);

        config.postProcessing.keepRawPoints = true;
        config.postProcessing.enableSimplification = true;
        engine.SetConfig(config);
        const auto kept = draw();
        assert(kept.rawModeledPoints.size() == plain.modeledPoints.size());
        assert(kept.modeledPoints.size() < kept.rawModeledPoints.size() / 4);
        assert(kept.modeledPoints.capacity() < kept.rawModeledPoints.size() / 2);  // The memory is released
        std::cout << "  ✓ Stored strokes: only the final line unless asked, simplification frees memory." << std::endl;
    }

    // A snapped shape keeps the brush it was drawn with
    {
        Folio::InkEngine engine;
        Folio::Brush brush;
        brush.name = "red marker";
        brush.widthMm = 7.0f;
        brush.color = Folio::ColorRgba{255, 0, 0, 255};
        engine.BeginStroke(0, 0, 0.5f, 0.0, brush);
        for (int i = 1; i <= 60; ++i) engine.AppendPoint(i, 0, 0.5f, i / 240.0);
        const auto snap = engine.SnapStroke();
        assert(snap.type != Folio::RecognizedShapeType::None);
        const auto snapped = engine.FinishStroke();
        assert(snapped.brush.name == brush.name && snapped.brush.widthMm == brush.widthMm);
        assert(snapped.brush.color.r == brush.color.r && snapped.brush.color.g == brush.color.g);
        assert(snapped.rawModeledPoints.empty());

        // With keepRawPoints on, the line as drawn comes back beside the shape
        Folio::InkingConfig config = engine.GetConfig();
        config.postProcessing.keepRawPoints = true;
        engine.SetConfig(config);
        engine.BeginStroke(0, 0, 0.5f, 0.0, brush);
        for (int i = 1; i <= 60; ++i) engine.AppendPoint(i, 0, 0.5f, i / 240.0);
        engine.SnapStroke();
        assert(engine.FinishStroke().rawModeledPoints.size() > 2);
        std::cout << "  ✓ Snapped shapes: the brush is kept, the freehand line only if asked." << std::endl;
    }

    // Reshaping after a snap: a moved line still ends at the pen, and a shape snapped after your own
    // points has the width of those points
    {
        Folio::InkEngine engine;
        const auto draw = [&engine] {
            engine.BeginStroke(10, 10, 0.5f, 0.0, Folio::Brush{});
            for (int i = 1; i <= 60; ++i) engine.AppendPoint(10 + i, 10, 0.5f, i / 240.0);
        };
        draw();
        assert(engine.SnapToShape(Folio::ShapeFromLine({10, 10}, {70, 10})));
        engine.MoveSnappedShape(0, 20);
        engine.AppendPoint(90, 30, 0.5f, 0.5);
        const Folio::StrokePoint first = engine.GetLiveModeledPoints().front();
        const Folio::StrokePoint last = engine.GetLiveModeledPoints().back();
        assert(std::hypot(first.x - 10, first.y - 30) < 1e-6);
        assert(std::hypot(last.x - 90, last.y - 30) < 1e-6);

        draw();
        assert(engine.ReplaceStroke({{0, 0, 1.0f}, {20, 0, 1.0f}}));
        Folio::ShapeDefinition circle;
        circle.kind = Folio::ShapeKind::Ellipse;
        circle.width = circle.height = 20;
        assert(engine.SnapToShape(circle));
        assert(engine.GetLiveModeledPoints().front().r == 1.0f);
        std::cout << "  ✓ Reshaping: a moved line ends at the pen, a snapped shape is never invisible." << std::endl;
    }

    // Snow keeps falling when the document changes all the time
    {
        const std::vector<Folio::StrokePoint> cloud{{0, 0, 3.0f}, {30, 0, 3.0f}};
        const auto snowfall = [&cloud](bool rebuildEveryFrame) {
            Folio::SnowSimulation snow;
            snow.BeginScene();
            snow.AddCloud(cloud, 3.0f);
            for (int frame = 0; frame < 600; ++frame) {
                if (rebuildEveryFrame) {
                    snow.BeginScene();
                    snow.AddCloud(cloud, 3.0f);
                    snow.EndScene();
                }
                snow.Step(1.0 / 60.0);
            }
            return static_cast<double>(snow.FallingCount() + snow.SettledCount());
        };
        const double steady = snowfall(false);
        const double busy = snowfall(true);
        assert(steady > 50.0 && busy > 0.6 * steady && busy < 1.4 * steady);
        std::cout << "  ✓ Snow: falls as fast when the document keeps changing." << std::endl;
    }

    // A stored stroke looks like the one drawn live: the plain pen, dashes and a tapped dot
    {
        Folio::InkEngine engine;
        Folio::InkingConfig config = engine.GetConfig();
        config.postProcessing.enableSimplification = false;  // It would leave 2 points of this line
        engine.SetConfig(config);
        const auto draw = [&engine](const Folio::Brush& brush, int samples) {
            engine.BeginStroke(0, 0, 0.5f, 0.0, brush);
            for (int i = 1; i <= samples; ++i) engine.AppendPoint(i, 0, 0.5f, i / 240.0);
            const auto stroke = engine.FinishStroke();
            std::vector<Folio::CapsuleInstance> capsules;
            Folio::InkEngine::BuildBrushCapsules(stroke.modeledPoints, stroke.brush, 10.0, capsules, 1.0);
            assert(!Folio::InkEngine::BuildBrushOutline(stroke.modeledPoints, stroke.brush).toSvgPath().empty());
            return capsules.size();
        };
        Folio::Brush dashed;
        dashed.pattern = Folio::StrokePattern::Dashed;
        const size_t solidCount = draw(Folio::Brush{}, 60);
        assert(solidCount > 10);
        assert(draw(dashed, 60) > 0 && draw(dashed, 60) != solidCount);
        assert(draw(Folio::Brush{}, 0) == 1);
        assert(draw(Folio::InkEngine::GetBrushPreset(Folio::BrushPreset::Highlighter), 0) == 1);
        std::cout << "  ✓ Stored strokes: plain, dashed and tapped strokes are drawn." << std::endl;
    }

    // What is drawn while the pen is down follows the brush
    {
        const auto same = [](std::span<const Folio::CapsuleInstance> a, const std::vector<Folio::CapsuleInstance>& b) {
            return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size_bytes()) == 0;
        };
        int checked = 0;
        for (const Folio::Brush& brush : Folio::InkEngine::GetBuiltInBrushPresets()) {
            Folio::InkEngine engine;
            engine.BeginStroke(0, 0, 0.5f, 0.0, brush);
            for (int i = 1; i <= 80; ++i) engine.AppendPoint(i * 0.8, 3 * std::sin(i * 0.1), 0.6f, i / 240.0);

            std::vector<Folio::StrokePoint> points = engine.GetLiveModeledPoints();
            const auto live = engine.LiveCapsuleSpan();
            const bool effects = !engine.LiveCoatEnds().empty();
            const auto& tail = engine.GetPredictedPoints();
            if (effects && tail.size() > 1) points.insert(points.end(), tail.begin() + 1, tail.end());
            std::vector<Folio::CapsuleInstance> expected;
            std::vector<uint32_t> ends;
            Folio::InkEngine::BuildBrushCapsules(points, brush, 80 / 240.0, expected, 0.0, &ends, &engine.GetConfig());
            assert(same(live, expected));
            if (effects) {
                assert(engine.PredictedCapsuleSpan().empty());
                assert(engine.LiveCoatEnds().size() == ends.size() && engine.LiveCoatEnds().back() == expected.size());
                ++checked;
                // Dropping a stale tail rebuilds the line without it
                engine.HidePrediction();
                Folio::InkEngine::BuildBrushCapsules(engine.GetLiveModeledPoints(), brush, 80 / 240.0,
                                                     expected, 0.0, &ends, &engine.GetConfig());
                assert(same(engine.LiveCapsuleSpan(), expected));
            }
        }
        assert(checked > 5);
        std::cout << "  ✓ Live strokes follow the brush (" << checked << " brushes with effects)." << std::endl;
    }

    // The predicted tail is dropped when samples stop, and is shorter on a curve
    {
        // How far the tail reaches past the pen, drawing fast along a line or an arc of 8 mm radius
        const auto reach = [](bool curved, bool shorten) {
            Folio::InkEngine engine;
            Folio::InkingConfig config = engine.GetConfig();
            config.prediction.shortenOnTurns = shorten;
            config.prediction.durationMs = 20.0f;
            engine.SetConfig(config);
            double x = 0, y = 0;
            engine.BeginStroke(0, 0, 0.5f, 0.0, Folio::Brush{});
            for (int i = 1; i <= 60; ++i) {
                const double a = i * 0.05;
                x = curved ? 8 * std::sin(a) : i * 0.4;
                y = curved ? 8 * (1 - std::cos(a)) : 0.0;
                engine.AppendPoint(x, y, 0.5f, i / 240.0);
            }
            const auto& tail = engine.GetPredictedPoints();
            return tail.empty() ? 0.0 : std::hypot(tail.back().x - x, tail.back().y - y);
        };
        assert(std::abs(reach(false, true) - reach(false, false)) < 1e-6);  // Straight: unchanged
        assert(reach(true, true) < reach(true, false));

        Folio::InkEngine engine;
        engine.BeginStroke(0, 0, 0.5f, 0.0, Folio::Brush{});
        for (int i = 1; i <= 40; ++i) engine.AppendPoint(i * 0.5, 0, 0.5f, i / 240.0);
        assert(!engine.GetPredictedPoints().empty());
        assert(!engine.DropStalePrediction(40 / 240.0 + 0.010));  // 10 ms: still fresh
        assert(engine.DropStalePrediction(40 / 240.0 + 0.050));
        assert(engine.GetPredictedPoints().empty() && engine.PredictedCapsuleSpan().empty());
        assert(!engine.DropStalePrediction(40 / 240.0 + 0.060));  // Nothing left to remove
        engine.AppendPoint(20.5, 0, 0.5f, 41 / 240.0);
        assert(!engine.GetPredictedPoints().empty());  // Back with the next sample
        std::cout << "  ✓ Prediction: an old tail is dropped, and it shortens on curves." << std::endl;
    }

    // Changing settings while the pen is down cancels the stroke instead of cutting it short
    {
        Folio::InkEngine engine;
        engine.BeginStroke(0, 0, 0.5f, 0.0, Folio::Brush{});
        engine.AppendPoint(5, 0, 0.5f, 1 / 240.0);
        engine.SetConfig(engine.GetConfig());
        assert(!engine.IsStrokeActive());
        assert(engine.FinishStroke().modeledPoints.empty());
        engine.BeginStroke(0, 0, 0.5f, 1.0, Folio::Brush{});  // The next stroke works as usual
        engine.AppendPoint(5, 0, 0.5f, 1.0 + 1 / 240.0);
        assert(!engine.FinishStroke().modeledPoints.empty());
        std::cout << "  ✓ Settings: changing them mid-stroke cancels it cleanly." << std::endl;
    }

    // The outline covers all the ink, and nothing else. It once lost the loops of handwriting, the
    // inside of sharp corners and sudden changes in width.
    {
        using Folio::StrokePoint;
        const auto line = [](int n, auto&& at) {
            std::vector<StrokePoint> points;
            for (int i = 0; i <= n; ++i) points.push_back(at(static_cast<double>(i) / n));
            return points;
        };
        // How many times the outline goes around a spot. Zero means there is no ink there.
        const auto timesAround = [](const Folio::InkPath& path, double x, double y) {
            const auto& points = path.points();
            int around = 0;
            size_t i = 0, loopStart = 0;
            const auto edge = [&](const Folio::PathPoint& a, const Folio::PathPoint& b) {
                if ((a.y <= y) == (b.y <= y)) return;
                if (a.x + (y - a.y) / (b.y - a.y) * (b.x - a.x) > x) around += a.y <= y ? 1 : -1;
            };
            for (const auto verb : path.verbs()) {
                assert(verb != Folio::PathVerb::CubicTo);  // Lines have none; only single dots do
                if (verb == Folio::PathVerb::MoveTo) loopStart = i++;
                if (verb == Folio::PathVerb::LineTo) { edge(points[i - 1], points[i]); ++i; }
                if (verb == Folio::PathVerb::Close) edge(points[i - 1], points[loopStart]);
            }
            return around;
        };

        const std::vector<std::vector<StrokePoint>> strokes = {
            line(600, [](double t) { return StrokePoint(t * 50 + 2 * std::cos(t * 38), 3 * std::sin(t * 38), 0.8f); }),    // Loops
            line(600, [](double t) { return StrokePoint(t * 30 + 1.2 * std::cos(t * 50), 2 * std::sin(t * 50), 1.2f); }),  // Loops tighter than the pen
            {{0, 0, 1.5f}, {10, 1, 1.5f}, {1, 3, 1.5f}, {12, 5, 1.5f}},                                                    // Sharp corners
            line(200, [](double t) { return StrokePoint(t < 0.5 ? t * 60 : (1 - t) * 60, 0, 1.0f); }),                     // There and back
            line(200, [](double t) { return StrokePoint(t * 50, 0, t < 0.5 ? 0.3f : 2.5f); }),                             // A sudden press
            line(300, [](double t) { return StrokePoint(t * 50, 0, static_cast<float>(1.2 + std::sin(t * 60))); }),        // Pressure up and down
        };
        for (size_t s = 0; s <= strokes.size(); ++s) {
            const bool isRing = s == strokes.size();  // The last one is a star, a closed shape
            const auto stroke = isRing ? Folio::BuildShapeStroke({.kind = Folio::ShapeKind::Star, .width = 30.0, .height = 30.0}, 1.0f)
                                       : strokes[s];
            const auto outline = Folio::InkEngine::BuildBrushOutline(stroke, Folio::Brush{}, nullptr, Folio::CapType::Round, isRing);

            // Dots of ink all along the stroke
            std::vector<StrokePoint> dots;
            for (size_t i = 1; i < stroke.size(); ++i) {
                const auto &a = stroke[i - 1], &b = stroke[i];
                const int steps = 1 + static_cast<int>(std::hypot(b.x - a.x, b.y - a.y) / 0.1);
                for (int k = 0; k <= steps; ++k) {
                    const double t = static_cast<double>(k) / steps;
                    dots.emplace_back(a.x + t * (b.x - a.x), a.y + t * (b.y - a.y), a.r + static_cast<float>(t) * (b.r - a.r));
                }
            }
            // Nothing missing: every dot is filled, almost to its edge
            for (size_t i = 0; i < dots.size(); i += 3) {
                for (int k = 0; k < 12; ++k) {
                    const double angle = k * 0.5236, reach = dots[i].r * 0.97;
                    assert(timesAround(outline, dots[i].x + reach * std::cos(angle), dots[i].y + reach * std::sin(angle)) != 0);
                }
            }
            // Nothing extra: no spot of the outline is outside the ink. Between a thin and a thick dot
            // the edge runs straight, a little outside the dots, hence the margin.
            for (const auto& p : outline.points()) {
                double outside = 1e9;
                for (const auto& dot : dots) outside = std::min(outside, std::hypot(p.x - dot.x, p.y - dot.y) - dot.r);
                assert(outside < 0.15);
            }
        }
        std::cout << "  ✓ Outline: covers all the ink and nothing else, even in loops and corners." << std::endl;
    }

    // Every type of fill works, and tiny spacing cannot make millions of dots
    {
        const std::vector<Folio::Point2D> square = {{0, 0}, {40, 0}, {40, 40}, {0, 40}};
        for (int type = 1; type <= static_cast<int>(Folio::InfillType::RadialGradient); ++type) {
            const Folio::InfillStyle style{.type = static_cast<Folio::InfillType>(type)};
            Folio::FillGeometry fill;
            assert(Folio::BuildFill(square, style, fill, 0.1));
            // Tiny spacing or a huge shape gives a limited amount of dots and lines
            Folio::InfillStyle dense = style;
            dense.spacingMm = 0.0001;
            Folio::BuildFill(square, dense, fill);
            assert(fill.lines.size() < 1100000);
        }

        // Where a gradient runs
        const auto across = Folio::GetGradientLine(square, {.type = Folio::InfillType::LinearGradient});
        assert(std::abs(across.start.x) < 1e-9 && std::abs(across.end.x - 40.0) < 1e-9);
        const auto round = Folio::GetGradientLine(square, {.type = Folio::InfillType::RadialGradient});
        assert(round.start.x == 20.0 && round.start.y == 20.0 && std::abs(round.end.x - 20.0 - 20.0 * std::sqrt(2.0)) < 1e-9);
        std::cout << "  ✓ Fills: every type draws, and dots cannot run away." << std::endl;
    }

    // Exported brushes keep their colors and opacity
    {
        std::vector<Folio::StrokePoint> line;  // Pressed harder and harder
        for (int i = 0; i <= 100; ++i) line.emplace_back(i, 0.0, 1.25f, i * 0.01f, 0.0f, 0.0f, 1.0 + 0.01 * i);
        const auto layersOf = [&](Folio::Brush brush) {
            brush.color = Folio::ColorRgba(0, 90, 220, 255);
            return Folio::InkEngine::BuildBrushOutlineLayers(line, brush);
        };
        // A plain pen: one layer, one color
        const auto pen = layersOf(Folio::Brush{});
        assert(pen.size() == 1 && pen[0].parts.size() == 1 && pen[0].opacity == 1.0f);
        assert(pen[0].parts[0].color.b == 220 && !pen[0].parts[0].path.empty());

        // Lights in five colors on a dark wire
        std::set<std::tuple<int, int, int>> colors;
        for (const auto& layer : layersOf(Folio::InkEngine::GetBrushPreset(Folio::BrushPreset::HolidayLights))) {
            for (const auto& part : layer.parts) colors.insert({part.color.r, part.color.g, part.color.b});
        }
        assert(colors.size() >= 6);

        // A coat of one opacity is one see-through layer: a shadow stays even where it overlaps itself
        const auto shadow = layersOf(Folio::InkEngine::GetBrushPreset(Folio::BrushPreset::DropShadow));
        assert(shadow.size() == 2 && std::abs(shadow[0].opacity - 0.65f) < 0.01f && shadow[1].opacity == 1.0f);

        // Pressure makes this coat darker, from 0.2 to 0.8. Its layers must add up to that.
        Folio::Brush shading;
        shading.AddCoat("Body").BindRange(Folio::ModulatorSource::Pressure, Folio::ModulatorTarget::OpacityScale, 0.2f, 0.8f);
        const auto layers = layersOf(shading);
        assert(layers.size() > 3);
        const auto opacityAt = [&](double x) {
            float clear = 1.0f;  // How much of the page still shows
            for (const auto& layer : layers) {
                for (const auto& part : layer.parts) {
                    if (x > part.path.bounds().x0 && x < part.path.bounds().x1) clear *= 1.0f - layer.opacity;
                }
            }
            return 1.0f - clear;
        };
        for (const double x : {5.0, 30.0, 55.0, 95.0}) assert(std::abs(opacityAt(x) - (0.2 + 0.006 * x)) < 0.07);

        // A pencil gets darker where it goes again, also in the export
        const auto pencil = Folio::InkEngine::GetBrushPreset(Folio::BrushPreset::GraphitePencil);
        const auto darkest = [&](int times) {
            std::vector<Folio::StrokePoint> rubbed;
            for (int i = 0; i <= 40 * times; ++i) {
                rubbed.emplace_back(std::abs((i + 40) % 80 - 40), 0.0, 1.25f, 0.4f, 0.0f, 0.0f, 1.0 + 0.01 * i);
            }
            float clear = 1.0f;
            const auto drawn = Folio::InkEngine::BuildBrushOutlineLayers(rubbed, pencil);
            for (const auto& layer : drawn) {
                clear *= 1.0f - layer.opacity;
                assert(!layer.parts[0].path.empty());
            }
            return 1.0f - clear;
        };
        assert(darkest(1) > 0.1f && darkest(3) > darkest(1) + 0.1f && darkest(3) < 1.0f);

        // The dots of a dotted line are exported where they are on the screen
        Folio::Brush dotted;
        dotted.pattern = Folio::StrokePattern::Dotted;
        for (auto& point : line) point.r = static_cast<float>(0.2 + 0.01 * point.x);  // Ever thicker
        std::vector<Folio::CapsuleInstance> dots;
        Folio::InkEngine::BuildBrushCapsules(line, dotted, 0.0, dots);
        const auto exported = Folio::InkEngine::BuildBrushOutline(line, dotted);
        assert(std::count(exported.verbs().begin(), exported.verbs().end(), Folio::PathVerb::Close) ==
               static_cast<std::ptrdiff_t>(dots.size()));
        std::cout << "  ✓ Export: brushes keep their colors and opacity." << std::endl;
    }

    // Every star becomes perfect, also one drawn unevenly
    {
        const auto snapsToPerfect = [](const std::vector<Folio::Point2D>& corners) {
            std::vector<Folio::StrokePoint> line;
            for (size_t i = 0; i < corners.size(); ++i) {
                const auto a = corners[i], b = corners[(i + 1) % corners.size()];
                for (int k = 0; k < 20; ++k) line.emplace_back(a.x + (b.x - a.x) * k / 20.0, a.y + (b.y - a.y) * k / 20.0, 0.4f);
            }
            line.emplace_back(corners[0].x, corners[0].y, 0.4f);
            const auto result = Folio::InkEngine::RecognizeShape(line, Folio::InkingConfig{});
            if (result.type != Folio::RecognizedShapeType::Star) return false;
            // All sides are equally long
            const auto star = Folio::BuildOutline(result.shape);
            double shortest = 1e9, longest = 0.0;
            for (size_t i = 0; i < star.size(); ++i) {
                const auto a = star[i], b = star[(i + 1) % star.size()];
                const double side = std::hypot(b.x - a.x, b.y - a.y);
                shortest = std::min(shortest, side);
                longest = std::max(longest, side);
            }
            return longest < 1.01 * shortest;
        };
        assert(snapsToPerfect({{109, 9}, {107, 25.2}, {124.4, 16.6}, {112.4, 33.4}, {111, 49.6},
                               {105.8, 38}, {88.2, 43}, {95.6, 35.4}, {83.4, 28.6}, {97, 27.8}}));

        // Drawn in one go, with lines that cross
        std::vector<Folio::Point2D> crossing;
        for (int i = 0; i < 5; ++i) {
            const double turn = (i * 144.0 + (i == 2 ? 24.0 : 0.0) - 90.0) * std::numbers::pi / 180.0;
            crossing.emplace_back(50.0 + 20.0 * std::cos(turn), 50.0 + 20.0 * std::sin(turn));
        }
        assert(snapsToPerfect(crossing));
        std::cout << "  ✓ Stars: uneven ones become perfect." << std::endl;
    }

    // The same movement of the hand gives the same line on the screen at every zoom. Zoomed in, the
    // engine once took the tiny steps on the page for a resting pen, and the ink lagged behind.
    {
        const auto write = [](float zoom) {
            Folio::InkEngine engine;
            const auto sampleAt = [&](int i) {
                Folio::StylusInputPoint sample{};
                sample.x = (20.0 + i * 0.15) / zoom;
                sample.y = (20.0 + 4.0 * std::sin(i * 0.05)) / zoom;
                sample.pressure = 0.5f;
                sample.timestampSec = 1.0 + i * 0.004;
                return sample;
            };
            Folio::Brush brush;
            brush.widthMm = 0.8f / zoom;
            engine.BeginStroke(sampleAt(0), brush, zoom);
            for (int i = 1; i < 200; ++i) {
                const auto sample = sampleAt(i);
                engine.IngestSamples({&sample, 1});
            }
            std::pair result{engine.GetLiveModeledPoints(), engine.GetPredictedPoints()};
            for (auto* points : {&result.first, &result.second}) {
                for (auto& point : *points) { point.x *= zoom; point.y *= zoom; }
            }
            return result;
        };
        const auto [usual, usualTail] = write(1.0f);
        assert(usualTail.size() > 1);
        for (const float zoom : {0.05f, 0.35f, 8.0f, 50.0f}) {
            const auto [line, tail] = write(zoom);
            assert(line.size() == usual.size() && tail.size() == usualTail.size());
            for (size_t i = 0; i < line.size(); ++i) {
                assert(std::hypot(line[i].x - usual[i].x, line[i].y - usual[i].y) < 0.01);
            }
            assert(std::hypot(tail.back().x - usualTail.back().x, tail.back().y - usualTail.back().y) < 0.05);
        }
        std::cout << "  ✓ Zoom: writing is the same at every zoom." << std::endl;
    }

    // Every line starts thin, also after the clean-up at pen up. A dot stays a dot.
    {
        const auto write = [](double speedMmPerSec, int samples, bool isThin, float zoom) {
            Folio::InkEngine engine;
            Folio::InkingConfig config = engine.GetConfig();
            config.dynamics.useVelocity = false;
            config.postProcessing.enableSimplification = false;
            config.postProcessing.keepRawPoints = true;
            if (!isThin) config.dynamics.startTaperWidths = config.dynamics.startTaperMs = 0.0f;
            engine.SetConfig(config);
            Folio::Brush brush;
            brush.widthMm = 0.8f / zoom;
            engine.BeginStroke(0.0, 0.0, 0.5f, 1.0, brush, zoom);
            for (int i = 1; i < samples; ++i) {
                engine.AppendPoint(speedMmPerSec * i * 0.002 / zoom, 0.0, 0.5f, 1.0 + i * 0.002);
            }
            return engine.FinishStroke();
        };
        for (const float zoom : {0.35f, 1.0f, 20.0f}) {
            for (const double speed : {40.0, 300.0}) {
                const auto thin = write(speed, 100, true, zoom);
                const auto full = write(speed, 100, false, zoom).modeledPoints;
                for (const auto* line : {&thin.rawModeledPoints, &thin.modeledPoints}) {
                    assert(line->size() == full.size());
                    assert(line->front().r < 0.25f * full.front().r);
                    assert(std::abs(line->back().r - full.back().r) < 1e-4f / zoom);
                    for (size_t i = 1; i < line->size(); ++i) {
                        assert((*line)[i].r > (*line)[i - 1].r - 1e-4f / zoom);
                    }
                }
            }
        }
        const auto dot = write(10.0, 10, true, 1.0f).modeledPoints;  // 0.2 mm long
        assert(dot.front().r > 0.8f * write(10.0, 10, false, 1.0f).modeledPoints.front().r);
        std::cout << "  ✓ Width: every line starts thin, a dot stays a dot." << std::endl;
    }

    // The same change of pressure over the same movement of the hand looks no sharper zoomed in
    {
        const auto sharpest = [](float zoom) {
            Folio::InkEngine engine;
            Folio::InkingConfig config = engine.GetConfig();
            config.dynamics.useVelocity = false;
            engine.SetConfig(config);
            Folio::Brush brush;
            brush.widthMm = 0.8f;
            engine.BeginStroke(0.0, 0.0, 0.2f, 1.0, brush, zoom);
            for (int i = 1; i < 300; ++i) {
                engine.AppendPoint(i * 0.12 / zoom, 0.0, i < 150 ? 0.2f : 0.8f, 1.0 + i * 0.004);
            }
            double most = 0.0;  // Of the width, to a mm of line
            const auto& line = engine.GetLiveModeledPoints();
            for (size_t i = 1; i < line.size(); ++i) {
                const double step = std::hypot(line[i].x - line[i - 1].x, line[i].y - line[i - 1].y);
                if (step > 1e-4) most = std::max(most, std::abs(line[i].r - line[i - 1].r) / step);
            }
            return most;
        };
        assert(sharpest(20.0f) < sharpest(1.0f));
        std::cout << "  ✓ Width: zooming in makes it no sharper." << std::endl;
    }

    std::cout << "[Folio-Sketch Tests] All regression tests passed successfully!" << std::endl;
    return 0;
}
