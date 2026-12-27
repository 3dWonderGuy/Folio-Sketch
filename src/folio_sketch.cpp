// The public API: a thin layer over the engine. It makes no ink itself, and nothing the engine
// already does is written again here: the functions pass the work on.
//
// Pen runs one InkEngine (engine/ink_engine.hpp) and does the small jobs that an app would
// otherwise have to remember on every frame.

#include "folio_sketch.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/stroke_collision.hpp"
#include "engine/post_processing/curve_smoothing.hpp"

namespace Folio {

// -------------------------------------------------------------------------------------------------
// Pen
// -------------------------------------------------------------------------------------------------

Pen::Pen() : m_engine(std::make_unique<InkEngine>()) {}
Pen::~Pen() = default;
Pen::Pen(Pen&&) noexcept = default;
Pen& Pen::operator=(Pen&&) noexcept = default;

const InkingConfig& Pen::GetSettings() const { return m_engine->GetConfig(); }

void Pen::SetSettings(const InkingConfig& settings) { m_engine->SetConfig(settings); }

void Pen::Down(const StylusInputPoint& sample, const Brush& brush, float zoom) {
  m_holdProgress = 0.0f;
  m_latestSec = sample.timestampSec;
  m_engine->BeginStroke(sample, brush, zoom);
}

void Pen::Move(const StylusInputPoint& sample) { Move({&sample, 1}); }

void Pen::Move(std::span<const StylusInputPoint> samples) {
  if (samples.empty()) return;

  m_latestSec = std::max(m_latestSec, samples.back().timestampSec);
  m_engine->IngestSamples(samples);
}

const Ink& Pen::Frame(double nowSec) {
  m_ink.capsules.clear();
  m_ink.coatEnds.clear();
  m_holdProgress = 0.0f;
  if (!m_engine->IsStrokeActive()) return m_ink;

  m_latestSec = std::max(m_latestSec, nowSec);

  // Snap to a shape if the pen has been still for long enough
  m_holdProgress = m_engine->UpdateHoldToSnap(nowSec);

  // A pen that stopped sends nothing, so take back a guess that has become too old
  m_engine->DropStalePrediction(nowSec);

  // The ink so far, then the guess. A brush with effects already has its guess in the ink.
  const auto ink = m_engine->LiveCapsuleSpan(nowSec);
  const auto guess = m_engine->PredictedCapsuleSpan();
  const auto coatEnds = m_engine->LiveCoatEnds();
  m_ink.capsules.assign(ink.begin(), ink.end());
  m_ink.capsules.insert(m_ink.capsules.end(), guess.begin(), guess.end());
  m_ink.coatEnds.assign(coatEnds.begin(), coatEnds.end());
  return m_ink;
}

void Pen::SetShapeAdjuster(ShapeAdjuster adjuster) {
  m_engine->SetShapeAdjuster(std::move(adjuster));
}

Stroke Pen::Up() {
  m_holdProgress = 0.0f;
  if (!m_engine->IsStrokeActive()) return {};

  FinishedStrokeData finished = m_engine->FinishStroke();

  Stroke stroke;
  stroke.brush = std::move(finished.brush);
  stroke.points = std::move(finished.modeledPoints);
  stroke.shape = std::move(finished.shape);
  stroke.rawPoints = std::move(finished.rawModeledPoints);
  stroke.endTimeSec = m_latestSec;
  return stroke;
}

void Pen::Cancel() {
  m_holdProgress = 0.0f;
  m_engine->CancelStroke();
}

bool Pen::IsDown() const { return m_engine->IsStrokeActive(); }

// -------------------------------------------------------------------------------------------------
// Finished strokes
// -------------------------------------------------------------------------------------------------

namespace {

// The points to draw a finished stroke with: its own, or those of a curve through them, which are
// then kept in `curve`.
std::span<const StrokePoint> GetDrawnPoints(const Stroke& stroke, const InkingConfig& settings,
                                            std::vector<StrokePoint>& curve) {
  // The corners of a snapped shape are there on purpose
  const bool isShape = stroke.shape.kind != ShapeKind::None;
  if (!settings.postProcessing.enableCurveSmoothing || isShape) return stroke.points;
  curve = SmoothCurves(stroke.points, settings.postProcessing.curveSmoothingMaxTurnDeg);
  return curve;
}

}  // namespace

Ink Draw(const Stroke& stroke, const InkingConfig& settings) {
  // As it would look an hour after the pen lifted
  constexpr double kLongAfterSec = 3600.0;
  const double end = std::max(stroke.endTimeSec, 1e-3);  // 0 would mean the pen is still down

  Ink ink;
  std::vector<StrokePoint> curve;
  InkEngine::BuildBrushCapsules(GetDrawnPoints(stroke, settings, curve), stroke.brush,
                                end + kLongAfterSec, ink.capsules, end, &ink.coatEnds, &settings);
  return ink;
}

Ink Draw(const Stroke& stroke, double nowSec, const InkingConfig& settings) {
  // Also for a stroke loaded from a file, whose times come from another clock
  if (!IsMoving(stroke, nowSec)) return Draw(stroke, settings);

  Ink ink;
  std::vector<StrokePoint> curve;
  InkEngine::BuildBrushCapsules(GetDrawnPoints(stroke, settings, curve), stroke.brush, nowSec,
                                ink.capsules, std::max(stroke.endTimeSec, 1e-3), &ink.coatEnds,
                                &settings);
  return ink;
}

std::vector<OutlineLayer> DrawVector(const Stroke& stroke, const InkingConfig& settings) {
  // A snapped shape has no ends: its last point joins the first
  std::vector<StrokePoint> curve;
  return InkEngine::BuildBrushOutlineLayers(GetDrawnPoints(stroke, settings, curve), stroke.brush,
                                            &settings, CapType::Round, stroke.shape.IsClosed());
}

bool IsMoving(const Stroke& stroke, double nowSec) {
  // Most animated brushes come to rest a moment after the pen lifts
  if (stroke.brush.settlingDurationSec > 0.0f) {
    const double sinceEnd = nowSec - stroke.endTimeSec;
    return sinceEnd >= 0.0 && sinceEnd < stroke.brush.settlingDurationSec;
  }
  // The others never stop
  return stroke.brush.isAnimated;
}

BoundingBox2D GetBounds(const Stroke& stroke, const InkingConfig& settings) {
  std::vector<StrokePoint> curve;
  return InkEngine::ComputeBrushBounds(GetDrawnPoints(stroke, settings, curve), stroke.brush,
                                       &settings);
}

// -------------------------------------------------------------------------------------------------
// Eraser
// -------------------------------------------------------------------------------------------------

namespace {

bool SamePlace(const Point2D& a, const Point2D& b) { return a.x == b.x && a.y == b.y; }

// Cuts one circle out of a line and adds what is left to `pieces`. StrokeSlicer finds where to cut.
// It only knows places and widths, so it gets one segment at a time, and the rest of the pen data
// is filled in from that segment's two ends. Returns true if anything was removed.
bool CutCircle(const std::vector<StrokePoint>& points, Point2D center, double radiusMm,
               std::vector<std::vector<StrokePoint>>& pieces) {
  const std::vector<Segment1D> segments = InkEngine::BuildHitTestSegments(points);

  // A dot is either gone or not
  if (points.size() == 1) {
    if (StrokeCollisionEngine::HitTestStroke(segments, center.x, center.y, radiusMm).hit) {
      return true;
    }
    pieces.push_back(points);
    return false;
  }

  bool cut = false;
  std::vector<StrokePoint> piece;  // The unbroken part being collected
  std::vector<std::vector<Segment1D>> kept;
  for (size_t i = 0; i < segments.size(); ++i) {
    const StrokePoint& start = points[i];
    const StrokePoint& end = points[i + 1];
    cut |= StrokeSlicer::SliceSegments({segments[i]}, center.x, center.y, radiusMm, kept);

    const double length = std::hypot(end.x - start.x, end.y - start.y);
    const auto pointAt = [&](const Point2D& place) {
      if (SamePlace(place, start)) return start;
      if (SamePlace(place, end)) return end;
      return PointBetween(start, end, std::hypot(place.x - start.x, place.y - start.y) / length);
    };
    for (const std::vector<Segment1D>& run : kept) {
      // After a gap, a new piece begins
      if (!piece.empty() && !SamePlace(piece.back(), run.front().p0)) {
        pieces.push_back(std::move(piece));
        piece.clear();
      }
      if (piece.empty()) piece.push_back(pointAt(run.front().p0));
      piece.push_back(pointAt(run.back().p1));
    }
  }
  if (!piece.empty()) pieces.push_back(std::move(piece));
  return cut;
}

}  // namespace

bool Touches(const Stroke& stroke, Point2D from, Point2D to, double radiusMm) {
  return StrokeCollisionEngine::HitTestStrokeSwept(InkEngine::BuildHitTestSegments(stroke.points),
                                                   from, to, radiusMm);
}

std::vector<Stroke> Erase(const Stroke& stroke, Point2D from, Point2D to, double radiusMm) {
  if (!Touches(stroke, from, to, radiusMm)) return {stroke};

  // Circles along the path, close enough together that the cut has a straight edge
  const double distance = std::hypot(to.x - from.x, to.y - from.y);
  const int steps = static_cast<int>(std::ceil(distance / std::max(radiusMm * 0.5, 0.05)));
  std::vector<std::vector<StrokePoint>> pieces = {stroke.points};
  bool cut = false;
  for (int i = 0; i <= steps; ++i) {
    const double t = steps > 0 ? static_cast<double>(i) / steps : 0.0;
    const Point2D center(from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t);
    std::vector<std::vector<StrokePoint>> left;
    for (const std::vector<StrokePoint>& piece : pieces) {
      cut |= CutCircle(piece, center, radiusMm, left);
    }
    pieces = std::move(left);
  }
  if (!cut) return {stroke};

  std::vector<Stroke> result;
  for (std::vector<StrokePoint>& piece : pieces) {
    Stroke& part = result.emplace_back();
    part.brush = stroke.brush;
    part.points = std::move(piece);
    part.endTimeSec = stroke.endTimeSec;
  }
  return result;
}

// -------------------------------------------------------------------------------------------------
// Shapes
// -------------------------------------------------------------------------------------------------

Stroke MakeStroke(const ShapeDefinition& shape, const Brush& brush) {
  Stroke stroke;
  stroke.brush = brush;
  stroke.shape = shape;
  // Curves as fine as the vector export, so that they stay round when zoomed in
  stroke.points = BuildShapeStroke(shape, brush.widthMm * 0.5f, kDefaultOutlineToleranceMm);
  return stroke;
}

Stroke MakeStroke(std::span<const Point2D> line, const Brush& brush) {
  Stroke stroke;
  stroke.brush = brush;
  stroke.points.reserve(line.size());
  for (const Point2D& p : line) stroke.points.emplace_back(p.x, p.y, brush.widthMm * 0.5f);
  return stroke;
}

ShapeDefinition FindShape(const Stroke& stroke, const InkingConfig& settings) {
  return InkEngine::RecognizeShape(stroke.points, settings).shape;
}

// -------------------------------------------------------------------------------------------------
// Fill
// -------------------------------------------------------------------------------------------------

FillGeometry Fill(const ShapeDefinition& shape, const InfillStyle& style, double softEdgeMm) {
  FillGeometry fill;
  if (!shape.IsClosed()) return fill;
  BuildFill(BuildOutline(shape, kDefaultOutlineToleranceMm), style, fill, softEdgeMm,
            BuildHoles(shape));
  return fill;
}

FillRegion FindArea(std::span<const Stroke* const> strokes, Point2D point,
                    const RegionFillSettings& settings) {
  // Every piece of every line is a wall that paint cannot cross
  std::vector<FillBarrier> walls;
  for (size_t i = 0; i < strokes.size(); ++i) {
    const std::vector<StrokePoint>& points = strokes[i]->points;
    for (size_t k = 0; k < points.size(); ++k) {
      const StrokePoint& a = points[k > 0 ? k - 1 : 0];
      const StrokePoint& b = points[k];
      walls.push_back({a, b, b.r, static_cast<uint32_t>(i)});
    }
  }
  return FindFillRegion(walls, point, settings);
}

// -------------------------------------------------------------------------------------------------
// Brushes
// -------------------------------------------------------------------------------------------------

Brush GetBrush(BrushPreset preset) { return InkEngine::GetBrushPreset(preset); }

std::vector<Brush> GetAllBrushes() { return InkEngine::GetBuiltInBrushPresets(); }

std::string SaveBrush(const Brush& brush) { return InkEngine::SaveBrush(brush); }

std::optional<Brush> LoadBrush(std::string_view text) { return InkEngine::LoadBrush(text); }

}  // namespace Folio
