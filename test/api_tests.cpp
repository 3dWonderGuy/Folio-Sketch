// Tests the library the way an app uses it, through folio_sketch.hpp. The engine is included only
// to compare with: the API has to give exactly the same ink.

// The checks below are asserts, which release builds would otherwise compile out.
#undef NDEBUG

#include "folio_sketch.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>

#include "engine/post_processing/curve_smoothing.hpp"

namespace {

using Folio::StylusInputPoint;

// A wavy line, one sample every 4 ms, with changing pressure and tilt
std::vector<StylusInputPoint> Wave() {
  std::vector<StylusInputPoint> samples;
  for (int i = 0; i < 150; ++i) {
    StylusInputPoint s;
    s.x = 20.0 + 0.5 * i;
    s.y = 30.0 + 6.0 * std::sin(i * 0.12);
    s.pressure = 0.5f + 0.3f * std::sin(i * 0.05f);
    s.tiltX = 0.6f;
    s.timestampSec = 5.0 + 0.004 * i;
    samples.push_back(s);
  }
  return samples;
}

bool Same(std::span<const Folio::CapsuleInstance> a, std::span<const Folio::CapsuleInstance> b) {
  return a.size() == b.size() &&
         (a.empty() || std::memcmp(a.data(), b.data(), a.size_bytes()) == 0);
}

// Every built-in brush gives the same ink through the API as through the engine: while drawing,
// just after the pen lifts, and at rest.
void SameInkAsTheEngine() {
  const auto samples = Wave();
  auto brushes = Folio::GetAllBrushes();
  brushes.push_back(Folio::Brush{});
  brushes.emplace_back().pattern = Folio::StrokePattern::Dashed;

  for (const Folio::Brush& brush : brushes) {
    Folio::Pen pen;
    Folio::InkEngine engine;
    pen.Down(samples[0], brush, 2.0f);
    engine.BeginStroke(samples[0], brush, 2.0f);
    assert(pen.IsDown());

    for (size_t i = 1; i < samples.size(); ++i) {
      pen.Move(samples[i]);
      const StylusInputPoint& s = samples[i];
      engine.AppendPoint(s.x, s.y, s.pressure, s.timestampSec, s.tiltX, s.tiltY);
      if (i % 4 != 0) continue;  // The screen refreshes less often than the pen reports

      const Folio::Ink& ink = pen.Frame(s.timestampSec);
      const auto live = engine.LiveCapsuleSpan(s.timestampSec);
      const auto guess = engine.PredictedCapsuleSpan();
      assert(!ink.capsules.empty() && ink.capsules.size() == live.size() + guess.size());
      assert(Same(std::span(ink.capsules).first(live.size()), live));
      assert(Same(std::span(ink.capsules).subspan(live.size()), guess));
      assert(ink.coatEnds.size() == engine.LiveCoatEnds().size());
    }

    const Folio::Stroke stroke = pen.Up();
    const Folio::FinishedStrokeData finished = engine.FinishStroke();
    const double end = samples.back().timestampSec;
    assert(!pen.IsDown() && pen.Frame(end).capsules.empty());
    assert(stroke.endTimeSec == end && stroke.brush.name == brush.name);
    assert(stroke.points.size() == finished.modeledPoints.size());

    const Folio::InkingConfig settings;
    // The API draws finished strokes with smooth curves; the engine draws the points it is given
    const auto points = Folio::SmoothCurves(finished.modeledPoints,
                                            settings.postProcessing.curveSmoothingMaxTurnDeg);
    std::vector<Folio::CapsuleInstance> expected;
    Folio::InkEngine::BuildBrushCapsules(points, brush, end + 0.2, expected, end, nullptr,
                                         &settings);
    assert(Same(Folio::Draw(stroke, end + 0.2).capsules, expected) || !brush.isAnimated);
    Folio::InkEngine::BuildBrushCapsules(points, brush, end + 3600.0, expected, end, nullptr,
                                         &settings);
    assert(!expected.empty() && Same(Folio::Draw(stroke).capsules, expected));

    // When IsMoving says it has stopped, it really looks as it does at rest
    assert(Folio::IsMoving(stroke, end + 0.2) == brush.isAnimated);
    assert(!Folio::IsMoving(stroke, end + 10.0));
    if (brush.settlingDurationSec > 0.0f) {
      Folio::InkEngine::BuildBrushCapsules(points, brush, end + brush.settlingDurationSec, expected,
                                           end, nullptr, &settings);
      const Folio::Ink rest = Folio::Draw(stroke);
      assert(rest.capsules.size() == expected.size());
      for (size_t i = 0; i < expected.size(); ++i) {
        assert(std::hypot(rest.capsules[i].pointB.x - expected[i].pointB.x,
                          rest.capsules[i].pointB.y - expected[i].pointB.y) < 0.1f);
      }
    }
    assert(!Folio::GetBounds(stroke).empty());

    // As outlines: in color, and in the same place as the ink
    Folio::BoundingBox2D box(1e9, 1e9, -1e9, -1e9);
    for (const Folio::OutlineLayer& layer : Folio::DrawVector(stroke)) {
      for (const Folio::OutlinePart& part : layer.parts) {
        assert(!part.path.empty() && !part.path.toSvgPath().empty());
        Folio::BoundingBox2D b;
        part.path.get_bounding_box(&b);
        box = {std::min(box.x0, b.x0), std::min(box.y0, b.y0), std::max(box.x1, b.x1),
               std::max(box.y1, b.y1)};
      }
    }
    const Folio::BoundingBox2D bounds = Folio::GetBounds(stroke);
    assert(!box.empty() && box.x0 > bounds.x0 - 0.1 && box.x1 < bounds.x1 + 0.1);
    assert(box.y0 > bounds.y0 - 0.1 && box.y1 < bounds.y1 + 0.1);

    // Text and back
    const auto loaded = Folio::LoadBrush(Folio::SaveBrush(brush));
    assert(loaded && Folio::SaveBrush(*loaded) == Folio::SaveBrush(brush));
  }
  std::cout << "  ✓ API: every brush gives the same ink as the engine." << std::endl;
}

// Holding the pen still at the end of a circle snaps it, with nothing to call but Frame
void HoldingSnapsToAShape() {
  Folio::Pen pen;
  Folio::InkingConfig settings = pen.GetSettings();
  settings.shapeSnapping.enableHoldToSnap = true;
  pen.SetSettings(settings);

  StylusInputPoint s;
  s.pressure = 0.6f;
  for (int i = 0; i <= 200; ++i) {
    const double angle = 2.0 * 3.14159265 * i / 200.0;
    s.x = 50.0 + 20.0 * std::cos(angle);
    s.y = 50.0 + 20.0 * std::sin(angle);
    s.timestampSec = 1.0 + 0.004 * i;
    if (i == 0)
      pen.Down(s, Folio::Brush{});
    else
      pen.Move(s);
  }

  // The pen rests and sends nothing; only the screen goes on refreshing
  float highest = 0.0f;
  double now = s.timestampSec;
  for (int i = 0; i < 240; ++i) {
    now += 1.0 / 120.0;
    pen.Frame(now);
    highest = std::max(highest, pen.GetHoldProgress());
  }
  assert(highest > 0.5f);

  const Folio::Stroke stroke = pen.Up();
  assert(stroke.shape.kind == Folio::ShapeKind::Ellipse);
  assert(std::abs(stroke.shape.width - 40.0) < 3.0);
  assert(stroke.endTimeSec == now);
  std::cout << "  ✓ API: holding the pen still snaps to a shape." << std::endl;
}

// After a snap the pen can resize the shape, or not, as the settings say
void KeepingTheSnappedShape() {
  for (const bool resize : {true, false}) {
    Folio::Pen pen;
    Folio::InkingConfig settings = pen.GetSettings();
    settings.shapeSnapping.resizeAfterSnap = resize;
    pen.SetSettings(settings);

    StylusInputPoint s;
    for (int i = 0; i <= 200; ++i) {
      const double angle = 2.0 * 3.14159265 * i / 200.0;
      s.x = 50.0 + 20.0 * std::cos(angle);
      s.y = 50.0 + 20.0 * std::sin(angle);
      s.timestampSec = 1.0 + 0.004 * i;
      if (i == 0)
        pen.Down(s, Folio::Brush{});
      else
        pen.Move(s);
    }
    double now = s.timestampSec;
    for (int i = 0; i < 120; ++i) pen.Frame(now += 1.0 / 120.0);
    assert(pen.GetEngine().IsStrokeSnapped());

    // 20 mm further out
    for (int i = 0; i < 40; ++i) {
      s.x += 0.5;
      s.timestampSec = now += 0.004;
      pen.Move(s);
    }
    const Folio::Stroke stroke = pen.Up();
    assert(resize ? stroke.shape.width > 70.0 : std::abs(stroke.shape.width - 40.0) < 3.0);

    // Round, without flat edges: the middle of every step is on the circle too
    const Folio::Point2D c = stroke.shape.center;
    for (size_t i = 1; i < stroke.points.size(); ++i) {
      const double x = (stroke.points[i].x + stroke.points[i - 1].x) / 2.0 - c.x;
      const double y = (stroke.points[i].y + stroke.points[i - 1].y) / 2.0 - c.y;
      assert(std::abs(std::hypot(x, y) - stroke.shape.width / 2.0) < 0.01);
    }
  }
  std::cout << "  ✓ API: a snapped shape is round, and can be kept as it is." << std::endl;
}

// The eraser: tapping, cutting a stroke in two, and erasing it whole
void Erasing() {
  const auto samples = Wave();
  Folio::Pen pen;
  pen.Down(samples[0], Folio::GetBrush(Folio::BrushPreset::FountainPen));
  pen.Move(std::span(samples).subspan(1));
  const Folio::Stroke stroke = pen.Up();
  const Folio::StrokePoint middle = stroke.points[stroke.points.size() / 2];

  // Far away: nothing happens, and the stroke comes back as it was
  const Folio::Point2D far(500.0, 500.0);
  assert(!Folio::Touches(stroke, far, far, 2.0));
  assert(Folio::Erase(stroke, far, far, 2.0).size() == 1);
  assert(Folio::Erase(stroke, far, far, 2.0)[0].points.size() == stroke.points.size());

  // Across the middle, in one fast swipe: two pieces, nothing left inside, pen data kept
  const Folio::Point2D above(middle.x, middle.y - 40.0), below(middle.x, middle.y + 40.0);
  assert(Folio::Touches(stroke, above, below, 1.0));
  const std::vector<Folio::Stroke> pieces = Folio::Erase(stroke, above, below, 1.0);
  assert(pieces.size() == 2);
  for (const Folio::Stroke& piece : pieces) {
    assert(piece.brush.name == stroke.brush.name && !Folio::Draw(piece).capsules.empty());
    for (size_t i = 0; i < piece.points.size(); ++i) {
      const Folio::StrokePoint& p = piece.points[i];
      assert(std::abs(p.x - middle.x) > 0.95 + p.r * 0.9);
      assert(p.pressure > 0.1f && p.tiltX > 0.5f && p.timestampSec > 4.9);
      if (i > 0) assert(p.timestampSec >= piece.points[i - 1].timestampSec);
    }
  }
  assert(pieces[0].points.front().x == stroke.points.front().x);
  assert(pieces[1].points.back().x == stroke.points.back().x);

  // All of it, and a dot
  assert(Folio::Erase(stroke, middle, middle, 200.0).empty());
  pen.Down(samples[0], Folio::Brush{});
  const Folio::Stroke dot = pen.Up();
  assert(Folio::Touches(dot, samples[0], samples[0], 0.5));
  assert(Folio::Erase(dot, samples[0], samples[0], 0.5).empty());
  assert(Folio::Erase(dot, far, far, 0.5).size() == 1);
  std::cout << "  ✓ API: the eraser cuts strokes and keeps the pen data." << std::endl;
}

// The eraser goes by the ink that the brush draws, which can be wider than the line or beside it
void ErasingWhatIsDrawn() {
  const auto samples = Wave();
  for (const Folio::Brush& brush : Folio::GetAllBrushes()) {
    Folio::Pen pen;
    pen.Down(samples[0], brush);
    pen.Move(std::span(samples).subspan(1));
    const Folio::Stroke stroke = pen.Up();

    // A small eraser on any visible ink touches it, and takes something away
    const Folio::Ink ink = Folio::Draw(stroke);
    for (size_t i = 0; i < ink.capsules.size(); i += 5) {
      const Folio::CapsuleInstance& c = ink.capsules[i];
      if ((c.colorRgba >> 24) == 0) continue;
      // Near the edge of the capsule, not in its middle
      const Folio::Point2D place(c.pointA.x, c.pointA.y - c.radii.x * 0.95);
      assert(Folio::Touches(stroke, place, place, 0.1));
      const std::vector<Folio::Stroke> pieces = Folio::Erase(stroke, place, place, 0.1);
      assert(pieces.size() != 1 || pieces[0].points.size() != stroke.points.size() ||
             pieces[0].points.front().x != stroke.points.front().x ||
             pieces[0].points.back().x != stroke.points.back().x);
    }

    // Just outside everything it draws there is nothing to touch
    const Folio::BoundingBox2D box = Folio::GetBounds(stroke);
    const Folio::Point2D left(box.x0 - 0.6, box.y0 - 0.6), right(box.x1 + 0.6, box.y0 - 0.6);
    assert(!Folio::Touches(stroke, left, right, 0.5));
  }

  // The edge of a thick highlighter, which is drawn wider than its line. What is left keeps clear
  // of the eraser.
  Folio::Brush highlighter = Folio::GetBrush(Folio::BrushPreset::Highlighter);
  highlighter.widthMm = 4.0f;
  std::vector<Folio::Point2D> line;
  for (int i = 0; i <= 60; ++i) line.emplace_back(i, 0.0);
  const Folio::Stroke wide = Folio::MakeStroke(line, highlighter);
  const Folio::Point2D edge(30.0, Folio::GetBounds(wide).y1 - 0.2);
  assert(edge.y > 2.5 && Folio::Touches(wide, edge, edge, 0.3));
  const std::vector<Folio::Stroke> halves = Folio::Erase(wide, edge, edge, 0.3);
  assert(halves.size() == 2);
  for (const Folio::Stroke& half : halves) assert(!Folio::Touches(half, edge, edge, 0.28));
  std::cout << "  ✓ API: the eraser touches all ink that a brush draws." << std::endl;
}

// Shapes from a menu, recognizing one, and filling
void ShapesAndFill() {
  Folio::ShapeDefinition circle;
  circle.kind = Folio::ShapeKind::Ellipse;
  circle.center = {50.0, 50.0};
  circle.width = circle.height = 40.0;
  const Folio::Stroke outline = Folio::MakeStroke(circle, Folio::Brush{});
  assert(outline.points.size() > 100 && !Folio::Draw(outline).capsules.empty());
  for (const Folio::StrokePoint& p : outline.points) {
    assert(std::abs(std::hypot(p.x - 50.0, p.y - 50.0) - 20.0) < 0.01);
  }
  assert(Folio::FindShape(outline).kind == Folio::ShapeKind::Ellipse);
  assert(std::abs(Folio::FindShape(outline).width - 40.0) < 1.0);

  // A line of the app's own: a sine wave
  std::vector<Folio::Point2D> wave;
  for (int i = 0; i <= 200; ++i) wave.emplace_back(10.0 + 0.4 * i, 50.0 + 8.0 * std::sin(i * 0.1));
  const Folio::Stroke sine = Folio::MakeStroke(wave, Folio::Brush{});
  assert(sine.points.size() == wave.size() && sine.shape.kind == Folio::ShapeKind::None);
  const Folio::BoundingBox2D box = Folio::GetBounds(sine);
  assert(std::abs(box.width() - 82.5) < 0.1 && std::abs(box.height() - 18.5) < 0.1);
  assert(!Folio::DrawVector(sine).empty());

  // Color inside, hatch lines inside, nothing inside a line
  Folio::InfillStyle style;
  style.type = Folio::InfillType::Solid;
  assert(!Folio::Fill(circle, style).mesh.indices.empty());
  style.type = Folio::InfillType::HatchDiagonal;
  assert(!Folio::Fill(circle, style).lines.empty());
  assert(Folio::Fill(Folio::ShapeFromLine({0, 0}, {10, 0}), style).lines.empty());

  // The paint bucket, in a box that two strokes close off together
  const auto line = [](std::vector<Folio::Point2D> corners) {
    Folio::Stroke s;
    for (const Folio::Point2D& c : corners) s.points.emplace_back(c.x, c.y, 0.5f);
    return s;
  };
  const Folio::Stroke left = line({{30, 10}, {10, 10}, {10, 30}, {30, 30}});
  const Folio::Stroke right = line({{30, 10}, {30, 30}});
  const Folio::Stroke elsewhere = line({{100, 100}, {120, 100}});
  const Folio::Stroke* page[] = {&elsewhere, &left, &right};
  const Folio::FillRegion area = Folio::FindArea(page, {20.0, 20.0});
  assert(area.status == Folio::RegionStatus::Ok);
  assert(area.areaMm2 > 340.0 && area.areaMm2 < 420.0);
  assert((area.sources == std::vector<uint32_t>{1, 2}));
  style.type = Folio::InfillType::Solid;
  assert(!Folio::Fill(Folio::ShapeFromRegion(area), style).mesh.indices.empty());
  assert(Folio::FindArea(page, {60.0, 60.0}).status == Folio::RegionStatus::Unbounded);
  std::cout << "  ✓ API: shapes can be placed, recognized and filled." << std::endl;
}

// The app has the last word on a snapped shape
void AdjustingShapes() {
  // Draws a straight line that is 4 degrees off level, holds still, and then drags the pen by
  // (dx, dy)
  const auto draw = [](Folio::Pen& pen, double dx, double dy) {
    StylusInputPoint s;
    for (int i = 0; i <= 100; ++i) {
      s.x = 10.0 + 0.5 * i;
      s.y = 20.0 + 0.5 * i * std::tan(4.0 * 3.14159265 / 180.0);
      s.timestampSec = 1.0 + 0.004 * i;
      if (i == 0)
        pen.Down(s, Folio::Brush{});
      else
        pen.Move(s);
    }
    double now = s.timestampSec;
    for (int i = 0; i < 120; ++i) pen.Frame(now += 1.0 / 120.0);
    assert(pen.GetEngine().IsStrokeSnapped());
    for (int i = 0; i < 40 && (dx != 0.0 || dy != 0.0); ++i) {
      s.x += dx / 40.0;
      s.y += dy / 40.0;
      s.timestampSec = now += 0.004;
      pen.Move(s);
    }
    return pen.Up();
  };

  // On its own, the library leaves the line as it was drawn
  Folio::Pen pen;
  assert(std::abs(draw(pen, 0.0, 0.0).shape.rotationRad) > 0.06);

  // An app that makes everything level, at the snap and while dragging
  int calls = 0;
  pen.SetShapeAdjuster([&](const Folio::ShapeDrag&, Folio::ShapeDefinition& shape) {
    ++calls;
    shape.rotationRad = 0.0;
  });
  assert(draw(pen, 0.0, 0.0).shape.rotationRad == 0.0 && calls == 1);
  assert(draw(pen, 10.0, 8.0).shape.rotationRad == 0.0 && calls > 10);

  // An app with a shape and an anchor of its own: a wave that starts where the line does. Dragging
  // along the line adds waves, dragging across it makes them higher.
  Folio::Point2D anchor;
  pen.SetShapeAdjuster([&](const Folio::ShapeDrag& drag, Folio::ShapeDefinition& shape) {
    const double half = 0.5 * drag.start.width;
    anchor = {drag.start.center.x - half * std::cos(drag.start.rotationRad),
              drag.start.center.y - half * std::sin(drag.start.rotationRad)};
    const double length = drag.pen.x - anchor.x;
    const double height = 2.0 + std::abs(drag.pen.y - drag.penStart.y);
    std::vector<Folio::Point2D> wave;
    for (double x = 0.0; x <= length; x += 0.25) {
      wave.push_back({anchor.x + x, anchor.y + height * std::sin(x)});
    }
    shape = Folio::ShapeFromPolygon(Folio::ShapeKind::Custom, wave);
  });
  const auto top = [](const Folio::Stroke& stroke) {
    Folio::Point2D least, most;
    Folio::ShapeBounds(stroke.shape, least, most);
    return most;
  };
  const Folio::Stroke small = draw(pen, 0.0, 0.0);
  const Folio::Point2D firstAnchor = anchor;
  const Folio::Stroke large = draw(pen, 20.0, 9.0);
  assert(small.shape.kind == Folio::ShapeKind::Custom);
  assert(top(large).x > top(small).x + 18.0 && top(large).y > top(small).y + 8.0);
  for (const Folio::Stroke* stroke : {&small, &large}) {  // The start stays where it is
    assert(std::hypot(stroke->points.front().x - firstAnchor.x,
                      stroke->points.front().y - firstAnchor.y) < 0.01);
  }

  // A shape that an app holds in place can still be pulled away: 1 mm at a time, on a 5 mm grid
  pen.SetShapeAdjuster([](const Folio::ShapeDrag&, Folio::ShapeDefinition& shape) {
    shape.center = {std::round(shape.center.x / 5.0) * 5.0, std::round(shape.center.y / 5.0) * 5.0};
  });
  StylusInputPoint s;
  s.timestampSec = 1.0;
  pen.Down(s, Folio::Brush{});
  s.x = 5.0;
  s.timestampSec = 1.1;
  pen.Move(s);
  Folio::ShapeDefinition square;
  square.kind = Folio::ShapeKind::Rectangle;
  square.width = square.height = 10.0;
  assert(pen.GetEngine().SnapToShape(square));
  for (int i = 0; i < 9; ++i) pen.GetEngine().MoveSnappedShape(1.0, 0.0);
  assert(pen.GetEngine().GetSnappedShape().center.x == 10.0);
  pen.Cancel();
  std::cout << "  ✓ API: the app can adjust snapped shapes." << std::endl;
}

// With few points a circle is an angular line, and curve smoothing makes it round again. Corners
// and snapped shapes stay as they are.
void SmoothingCurves() {
  constexpr double kRadius = 10.0;
  std::vector<Folio::Point2D> points;
  for (int i = 0; i <= 24; ++i) {  // Every 15 degrees
    const double angle = i * 3.14159265358979 / 12.0;
    points.push_back({kRadius * std::cos(angle), kRadius * std::sin(angle)});
  }
  const Folio::Stroke circle = Folio::MakeStroke(points, Folio::Brush{});
  // How far the middle of any capsule is from the circle, mm
  const auto worstMiss = [&](const Folio::Ink& ink) {
    double worst = 0.0;
    for (const Folio::CapsuleInstance& c : ink.capsules) {
      const double x = 0.5 * (c.pointA.x + c.pointB.x), y = 0.5 * (c.pointA.y + c.pointB.y);
      worst = std::max(worst, std::abs(std::hypot(x, y) - kRadius));
    }
    return worst;
  };
  Folio::InkingConfig straight;
  straight.postProcessing.enableCurveSmoothing = false;
  assert(Folio::Draw(circle, straight).capsules.size() == 24);
  assert(worstMiss(Folio::Draw(circle, straight)) > 0.08);

  const Folio::InkingConfig settings;  // On unless the app turns it off
  assert(Folio::Draw(circle, settings).capsules.size() > 80);
  assert(worstMiss(Folio::Draw(circle, settings)) < 0.03);

  // A right angle stays sharp, and straight lines get no extra points
  const std::vector<Folio::Point2D> corner = {{0, 0}, {5, 0}, {10, 0}, {10, 5}, {10, 10}};
  const Folio::Stroke angle = Folio::MakeStroke(corner, Folio::Brush{});
  assert(Same(Folio::Draw(angle, settings).capsules, Folio::Draw(angle, straight).capsules));

  // Points at the same place do no harm
  const std::vector<Folio::Point2D> twice = {{0, 0}, {0, 0}, {5, 1}, {5, 1}, {9, 4}};
  for (const auto& c : Folio::Draw(Folio::MakeStroke(twice, Folio::Brush{}), settings).capsules) {
    assert(std::isfinite(c.pointB.x) && std::isfinite(c.pointB.y));
  }

  // A shape keeps its corners, also those that are not sharp
  Folio::Stroke shape = circle;
  shape.shape.kind = Folio::ShapeKind::RegularPolygon;
  assert(Same(Folio::Draw(shape, settings).capsules, Folio::Draw(circle, straight).capsules));
  std::cout << "  ✓ API: curve smoothing keeps round lines round." << std::endl;
}

// A thin, light stroke is drawn as thin as its points are, also at its start
void ThinStrokesStayThin() {
  Folio::Brush brush = Folio::GetBrush(Folio::BrushPreset::StandardSolid);
  brush.widthMm = 0.2f;
  brush.usePressure = true;

  StylusInputPoint s;
  s.pressure = 0.1f;
  s.timestampSec = 1.0;
  Folio::Pen pen;
  pen.Down(s, brush);
  for (int i = 1; i < 60; ++i) {
    s.x = 0.2 * i;
    s.timestampSec = 1.0 + 0.004 * i;
    pen.Move(s);
  }
  Folio::Stroke stroke = pen.Up();

  const auto widest = [](const Folio::Stroke& drawn) {
    float radius = 0.0f;
    for (const auto& c : Folio::Draw(drawn).capsules) {
      radius = std::max({radius, c.radii.x, c.radii.y});
    }
    return radius;
  };
  float saved = 0.0f;
  for (const Folio::StrokePoint& p : stroke.points) saved = std::max(saved, p.r);
  assert(stroke.points.front().r < 0.01f);  // Thin enough to matter
  assert(widest(stroke) > 0.0f && widest(stroke) <= saved * 1.01f);

  // Points with no thickness at all, as in some imported lines, get the brush's
  for (Folio::StrokePoint& p : stroke.points) p.r = 0.0f;
  assert(std::abs(widest(stroke) - 0.5f * brush.widthMm) < 1e-4f);
  std::cout << "  ✓ API: thin strokes stay thin." << std::endl;
}

// While the pen writes, the start of the line is thin from the first moment and never shrinks. A pen
// that stays where it touched down makes a dot, and so does a quick tap when it lifts.
void StartingThin() {
  Folio::Brush brush = Folio::GetBrush(Folio::BrushPreset::StandardSolid);
  brush.usePressure = true;
  const auto startWidth = [](const Folio::Ink& ink) { return 2.0f * ink.capsules.front().radii.x; };

  for (const float width : {0.3f, 1.0f, 3.0f}) {
    for (const double speed : {10.0, 20.0, 60.0, 300.0}) {  // mm/s
      brush.widthMm = width;
      StylusInputPoint s;
      s.pressure = 0.4f;
      s.timestampSec = 1.0;
      Folio::Pen pen;
      pen.Down(s, brush);
      float before = startWidth(pen.Frame(1.0));
      assert(before > 0.0f && before < 0.2f * width);
      for (int i = 1; i <= 60; ++i) {
        s.x = speed * 0.004 * i;
        s.timestampSec = 1.0 + 0.004 * i;
        pen.Move(s);
        const float now = startWidth(pen.Frame(s.timestampSec));
        assert(now > before - 1e-4f && now < 0.2f * width);
        before = now;
      }
    }
  }

  brush.widthMm = 1.0f;
  StylusInputPoint s;
  s.pressure = 0.4f;
  s.timestampSec = 1.0;
  Folio::Pen pen;
  pen.Down(s, brush);
  const float tap = startWidth(Folio::Draw(pen.Up()));
  assert(tap > 0.5f);

  pen.Down(s, brush);
  float before = 0.0f;
  for (int i = 0; i <= 30; ++i) {  // It sends nothing while it rests
    const float now = startWidth(pen.Frame(1.0 + 0.01 * i));
    assert(now >= before);
    before = now;
  }
  assert(std::abs(before - tap) < 1e-4f);
  assert(std::abs(startWidth(Folio::Draw(pen.Up())) - tap) < 1e-4f);
  std::cout << "  ✓ API: a line starts thin, a resting pen makes a dot." << std::endl;
}

// How far the edge of `a` lies outside the ink of `b` at worst, mm
double FarthestOutside(const Folio::Ink& a, const Folio::Ink& b) {
  double worst = 0.0;
  for (const Folio::CapsuleInstance& c : a.capsules) {
    for (const double t : {0.0, 0.25, 0.5, 0.75, 1.0}) {
      const double x = c.pointA.x + t * (c.pointB.x - c.pointA.x);
      const double y = c.pointA.y + t * (c.pointB.y - c.pointA.y);
      const double radius = c.radii.x + t * (c.radii.y - c.radii.x);
      double nearest = 1e9;  // By how much the circle here sticks out of the best circle of b
      for (const Folio::CapsuleInstance& d : b.capsules) {
        const double dx = d.pointB.x - d.pointA.x, dy = d.pointB.y - d.pointA.y;
        const double length = dx * dx + dy * dy;
        const double along = (x - d.pointA.x) * dx + (y - d.pointA.y) * dy;
        const double at = length > 0.0 ? std::clamp(along / length, 0.0, 1.0) : 0.0;
        const double away = std::hypot(d.pointA.x + at * dx - x, d.pointA.y + at * dy - y);
        nearest = std::min(nearest, away + radius - (d.radii.x + at * (d.radii.y - d.radii.x)));
      }
      worst = std::max(worst, nearest);
    }
  }
  return worst;
}

// Drawn for a small size, plain lines lose most of their capsules, and nobody can see it
void DrawingLessDetail() {
  // Wild lines: loops, sharp turns, points at the same place, and changing width
  unsigned seed = 7;
  const auto random = [&seed] {  // 0 to 1, the same on every computer
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) / 16777216.0;
  };
  Folio::Brush pen = Folio::GetBrush(Folio::BrushPreset::StandardSolid);
  size_t all = 0, seen = 0;
  for (int line = 0; line < 60; ++line) {
    Folio::Stroke stroke;
    stroke.brush = line % 2 == 0 ? pen : Folio::Brush{};
    double x = 0.0, y = 0.0, heading = 0.0, turning = 0.0, radius = 0.3;
    for (int i = 0; i < 120; ++i) {
      if (random() < 0.05) turning = random() - 0.5;
      if (random() < 0.03) heading += 6.0 * random();
      heading += turning;
      const double step = random() < 0.1 ? 0.0 : 0.4 * random();
      x += step * std::cos(heading);
      y += step * std::sin(heading);
      radius = std::clamp(radius + 0.1 * (random() - 0.5), 0.02, 0.6);
      stroke.points.emplace_back(x, y, static_cast<float>(radius));
    }
    const Folio::Ink full = Folio::Draw(stroke);
    assert(Same(Folio::Draw(stroke, Folio::DrawDetail{}).capsules, full.capsules));
    for (const double pxPerMm : {3.78, 1.9, 0.95, 0.38, 0.19}) {
      const Folio::DrawDetail detail{pxPerMm};
      const Folio::Ink less = Folio::Draw(stroke, detail);
      const double worst = std::max(FarthestOutside(full, less), FarthestOutside(less, full));
      assert(!less.capsules.empty() && less.coatEnds.size() == full.coatEnds.size());
      assert(worst * pxPerMm <= detail.maxErrorPx);
      all += full.capsules.size();
      seen += less.capsules.size();
    }
  }
  assert(3 * seen < all);

  // What is almost nothing still draws something
  const Folio::DrawDetail tiny{0.01};
  for (const auto& points : std::vector<std::vector<Folio::Point2D>>{
           {{1, 1}}, {{1, 1}, {2, 1}}, {{1, 1}, {1, 1}, {1, 1}, {1, 1}}}) {
    const Folio::Ink ink = Folio::Draw(Folio::MakeStroke(points, pen), tiny);
    assert(!ink.capsules.empty() && ink.capsules.front().radii.x > 0.0f);
  }

  // Dashes, dots and every brush that is more than a plain line stay exactly as they are
  Folio::Pen writer;
  const auto samples = Wave();
  auto brushes = Folio::GetAllBrushes();
  for (const auto pattern : {Folio::StrokePattern::Dashed, Folio::StrokePattern::Dotted}) {
    brushes.emplace_back().pattern = pattern;
  }
  for (const Folio::Brush& brush : brushes) {
    if (brush.pattern == Folio::StrokePattern::Solid && Folio::InkEngine::IsPlainPen(brush)) {
      continue;
    }
    writer.Down(samples.front(), brush);
    writer.Move(std::span(samples).subspan(1));
    const Folio::Stroke stroke = writer.Up();
    assert(Same(Folio::Draw(stroke, tiny).capsules, Folio::Draw(stroke).capsules));
  }
  std::cout << "  ✓ API: small strokes are drawn with less, and look the same." << std::endl;
}

// SVG text becomes a path again, and paths become strokes and filled shapes
void ReadingSvgPaths() {
  using Folio::InkPath;
  const auto read = [](std::string_view text) {
    const auto path = InkPath::fromSvgPath(text);
    assert(path);
    return *path;
  };
  const auto isNear = [](const InkPath& a, const InkPath& b, float mm) {
    if (a.verbs() != b.verbs() || a.points().size() != b.points().size()) return false;
    for (size_t i = 0; i < a.points().size(); ++i) {
      if (std::abs(a.points()[i].x - b.points()[i].x) > mm) return false;
      if (std::abs(a.points()[i].y - b.points()[i].y) > mm) return false;
    }
    return true;
  };

  // What the library writes, it reads back
  Folio::Pen pen;
  const auto samples = Wave();
  pen.Down(samples.front(), Folio::Brush{});
  pen.Move(std::span(samples).subspan(1));
  InkPath written = Folio::DrawVector(pen.Up()).front().parts.front().path;
  written.addCircle(-3.0, 4.5, 2.0);
  assert(isNear(read(written.toSvgPath()), written, 0.0051f));
  assert(read("").empty() && read(" \n").empty());

  // Every command, from the corner of the page and from the last place, gives the same path
  const InkPath big = read(
      "M10 10L20 10H30V20C30 25 25 30 20 30S10 25 10 20Q5 15 10 10T20 10A5 5 0 0 1 30 10ZM1 2 3 4");
  const InkPath small = read(
      "m10,10l10,0h10v10c0 5-5 10-10 10s-10-5-10-10q-5-5 0-10t10 0a5 5 0 0110 0zm-9-8 2 2");
  assert(isNear(big, small, 1e-4f));
  assert(isNear(read("M1.5.5-2e1+3E-1"), read("M 1.5 , .5 L -20 , 0.3"), 1e-5f));
  // A smooth curve goes on in the same direction, and starts straight after anything else
  assert(isNear(read("M0 0C0 1 1 2 2 2S4 1 4 0"), read("M0 0C0 1 1 2 2 2C3 2 4 1 4 0"), 1e-5f));
  assert(isNear(read("M0 0L2 2S4 1 4 0"), read("M0 0L2 2C2 2 4 1 4 0"), 1e-5f));

  // Arcs lie on their circle, and the two flags pick one of the four ways round
  const auto arcSpan = [&](const char* text, Folio::Point2D center) {
    double turned = 0.0;
    const auto line = Folio::MakeStrokes(read(text), Folio::Brush{}, 0.001).front().points;
    for (size_t i = 0; i < line.size(); ++i) {
      assert(std::abs(std::hypot(line[i].x - center.x, line[i].y - center.y) - 5.0) < 0.005);
      if (i == 0) continue;
      const double ax = line[i - 1].x - center.x, ay = line[i - 1].y - center.y;
      const double bx = line[i].x - center.x, by = line[i].y - center.y;
      turned += std::atan2(ax * by - ay * bx, ax * bx + ay * by);
    }
    return turned / 3.14159265358979 * 180.0;
  };
  assert(std::abs(arcSpan("M5 0A5 5 0 0 1 0 5", {0, 0}) - 90.0) < 0.1);
  assert(std::abs(arcSpan("M5 0A5 5 0 1 0 0 5", {0, 0}) + 270.0) < 0.1);
  assert(std::abs(arcSpan("M5 0A5 5 0 0 0 0 5", {5, 5}) + 90.0) < 0.1);
  assert(std::abs(arcSpan("M5 0A5 5 0 1 1 0 5", {5, 5}) - 270.0) < 0.1);
  assert(std::abs(std::abs(arcSpan("M-5 0A1 1 0 0 1 5 0", {0, 0})) - 180.0) < 0.1);  // Too small
  // A tilted ellipse: 6 long and 2 wide, standing upright
  const auto upright = Folio::MakeStrokes(read("M0-6A6 2 90 0 1 0 6"), Folio::Brush{}).front();
  const auto right = std::max_element(upright.points.begin(), upright.points.end(),
                                      [](const auto& a, const auto& b) { return a.x < b.x; });
  assert(std::abs(right->x - 2.0) < 0.06);

  // Damaged text gives nothing, and no text can crash it
  for (const char* text : {"L1 1", "M", "M1", "M1,", "M1,,2", "M1 2,", "M1 2X3", "M1 2L3", "5 5",
                           "M1 2Z3", "M1e 2", "Mnan 1", "M1e99 1", "M- 1", "M0 0A5 5 0 2 1 9 9",
                           "M0 0C1 1 2 2 3", "M,1 2"}) {
    assert(!InkPath::fromSvgPath(text));
  }
  const std::string good = "M10-10.5e1C30 25,25 30 20 30A5 5 0 0110 0ZM1 2H3v4";
  for (size_t i = 0; i < good.size(); ++i) {
    (void)InkPath::fromSvgPath(std::string_view(good).substr(0, i));
    for (int c = 0; c < 256; ++c) {
      std::string bad = good;
      bad[i] = static_cast<char>(c);
      if (const auto path = InkPath::fromSvgPath(bad)) (void)Folio::MakeStrokes(*path, {});
    }
  }

  // One stroke for each line. Z goes back to the start, where the next line may begin.
  Folio::Brush brush;
  brush.widthMm = 0.8f;
  const auto strokes = Folio::MakeStrokes(read("M0 0L9 0L9 9ZL5 5M20 0L30 0M1 1M40 0L40 0"), brush);
  assert(strokes.size() == 4);
  assert(strokes[0].points.size() == 4 && strokes[0].points.back().x == 0.0);
  assert(strokes[0].points[0].r == 0.4f && strokes[0].brush.widthMm == 0.8f);
  assert(strokes[1].points.front().x == 0.0 && strokes[1].points.back().x == 5.0);
  assert(strokes[2].points.size() == 2 && strokes[3].points.size() == 1);
  assert(Folio::Draw(strokes[3]).capsules.size() == 1);
  assert(Folio::MakeStrokes(InkPath{}, brush).empty());

  // Filled areas: two apart from each other. A loop that turns the other way is a hole with an
  // island in it, and one that turns the same way changes nothing.
  auto shapes = Folio::MakeShapes(
      read("M0 0H20V20H0ZM5 5V15H15V5ZM8 8H12V12H8ZM1 1H3V3H1ZM30 0H40V10H30Z"));
  assert(shapes.size() == 3);
  std::sort(shapes.begin(), shapes.end(),
            [](const auto& a, const auto& b) { return a.width > b.width; });
  assert(shapes[0].unitHoles.size() == 1 && shapes[2].unitHoles.empty());
  const auto area = [](const Folio::ShapeDefinition& shape) {
    const auto fill = Folio::Fill(shape, Folio::InfillStyle{.type = Folio::InfillType::Solid});
    double sum = 0.0;
    const auto& mesh = fill.mesh;
    for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
      const auto &a = mesh.vertices[mesh.indices[i]], &b = mesh.vertices[mesh.indices[i + 1]],
                 &c = mesh.vertices[mesh.indices[i + 2]];
      sum += std::abs((b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y)) / 2.0;
    }
    return sum;
  };
  assert(std::abs(area(shapes[0]) - 300.0) < 0.1);
  assert(std::abs(area(shapes[1]) - 100.0) < 0.1 && std::abs(area(shapes[2]) - 16.0) < 0.1);

  // Outlines that cross, repeat or touch: what they fill together, counted once
  const auto filled = [&](const char* text) {
    double sum = 0.0;
    for (const auto& shape : Folio::MakeShapes(read(text))) sum += area(shape);
    return sum;
  };
  assert(std::abs(filled("M0 0H10V10H0ZM5 5H15V15H5Z") - 175.0) < 0.1);
  assert(std::abs(filled("M0 0H10V10H0ZM0 0H10V10H0Z") - 100.0) < 0.1);
  assert(std::abs(filled("M0 0H10V10H0ZM5 5V15H15V5Z") - 150.0) < 0.1);   // Turns the other way
  assert(std::abs(filled("M0 0H10V10H0ZM0 2V8H5V2Z") - 70.0) < 0.1);      // A hole at the edge
  assert(std::abs(filled("M0 0H10V10H0ZM0 5L5 8L5 2Z") - 85.0) < 0.1);    // That touches one side
  assert(std::abs(filled("M0 0H5V5H0ZM5 5H10V10H5Z") - 50.0) < 0.1);      // At one corner
  // Boxes that share parts of their sides, around a hole: a real icon of a screen
  assert(std::abs(filled("M7 19h10v1h-10zm3-2h4v2h-4zm-6-13v13h16v-13zm1 1h14v9h-14z") - 100.0) <
         0.1);
  assert(Folio::MakeShapes(read("M0 0L9 9ZM1 1")).empty());
  std::cout << "  ✓ API: SVG paths become strokes and shapes." << std::endl;
}

// Calls in an unusual order do nothing, instead of crashing
void UnusualOrder() {
  Folio::Pen pen;
  StylusInputPoint s;
  s.timestampSec = 1.0;
  pen.Move(s);
  assert(pen.Frame(1.0).capsules.empty());
  assert(pen.Up().points.empty());

  // A tap is a dot
  pen.Down(s, Folio::Brush{});
  const Folio::Stroke dot = pen.Up();
  assert(Folio::Draw(dot).capsules.size() == 1);

  // Cancelled: nothing is left
  pen.Down(s, Folio::Brush{});
  pen.Cancel();
  assert(!pen.IsDown() && pen.Up().points.empty());

  // The engine behind a Pen is the one that draws
  pen.Down(s, Folio::Brush{});
  assert(pen.GetEngine().IsStrokeActive());
  pen.GetEngine().CancelStroke();
  assert(!pen.IsDown());

  // A stroke without points draws nothing
  assert(Folio::Draw(Folio::Stroke{}).capsules.empty());
  assert(Folio::DrawVector(Folio::Stroke{}).empty());

  // Pens can live in a list, one for each finger
  std::vector<Folio::Pen> pens(2);
  pens.emplace_back();
  pens[0].Down(s, Folio::Brush{});
  assert(pens[0].IsDown() && !pens[1].IsDown());
  std::cout << "  ✓ API: unusual calls are harmless." << std::endl;
}

}  // namespace

int main() {
  SameInkAsTheEngine();
  HoldingSnapsToAShape();
  KeepingTheSnappedShape();
  Erasing();
  ErasingWhatIsDrawn();
  ShapesAndFill();
  AdjustingShapes();
  SmoothingCurves();
  ThinStrokesStayThin();
  StartingThin();
  DrawingLessDetail();
  ReadingSvgPaths();
  UnusualOrder();
  std::cout << "[Folio-Sketch API] All tests passed." << std::endl;
}
