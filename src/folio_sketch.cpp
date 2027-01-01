// The public API: a thin layer over the engine. It makes no ink itself, and nothing the engine
// already does is written again here: the functions pass the work on.
//
// Pen runs one InkEngine (engine/ink_engine.hpp) and does the small jobs that an app would
// otherwise have to remember on every frame.

#include "folio_sketch.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

#include "core/segment_math.hpp"
#include "engine/post_processing/curve_smoothing.hpp"
#include "engine/post_processing/visible_detail.hpp"
#include "pipelines/vector/path_lines.hpp"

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

  // A pen that touched down and rests makes a dot
  m_engine->GrowRestingDot(nowSec);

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

// The ink of these points as it would look an hour after the pen lifted
Ink DrawAtRest(const Stroke& stroke, std::span<const StrokePoint> points,
               const InkingConfig& settings) {
  constexpr double kLongAfterSec = 3600.0;
  const double end = std::max(stroke.endTimeSec, 1e-3);  // 0 would mean the pen is still down

  Ink ink;
  InkEngine::BuildBrushCapsules(points, stroke.brush, end + kLongAfterSec, ink.capsules, end,
                                &ink.coatEnds, &settings);
  return ink;
}

// How far the line may turn from one piece to the next, if straight pieces may miss the curve by
// `errorMm`. A piece of length L that turns by a radians bulges out by about L * a / 8.
float FindUnseenTurnDeg(std::span<const StrokePoint> points, double errorMm) {
  constexpr double kDegreesPerRadian = 57.29577951308232;
  double longest = 0.0;
  for (size_t i = 1; i < points.size(); ++i) {
    const double dx = points[i].x - points[i - 1].x, dy = points[i].y - points[i - 1].y;
    longest = std::max(longest, dx * dx + dy * dy);
  }
  if (!(longest > 0.0)) return 0.0f;
  return static_cast<float>(
      std::min(180.0, 8.0 * errorMm / std::sqrt(longest) * kDegreesPerRadian));
}

// True if only the place and the thickness of the line matter, so that points can be left out
bool IsPlainLine(const Brush& brush) {
  return brush.pattern == StrokePattern::Solid && !brush.emitsSnow && InkEngine::IsPlainPen(brush);
}

}  // namespace

Ink Draw(const Stroke& stroke, const InkingConfig& settings) {
  std::vector<StrokePoint> curve;
  return DrawAtRest(stroke, GetDrawnPoints(stroke, settings, curve), settings);
}

Ink Draw(const Stroke& stroke, const DrawDetail& detail, const InkingConfig& settings) {
  if (!(detail.pxPerMm > 0.0) || !(detail.maxErrorPx > 0.0) || !IsPlainLine(stroke.brush)) {
    return Draw(stroke, settings);
  }
  // A curve that is a little less round uses up a part of the error, the points left out the rest
  const double errorMm = detail.maxErrorPx / detail.pxPerMm;
  constexpr double kCurveShare = 0.25;
  InkingConfig coarse = settings;
  float& maxTurnDeg = coarse.postProcessing.curveSmoothingMaxTurnDeg;
  if (maxTurnDeg > 0.0f) {
    maxTurnDeg = std::max(maxTurnDeg, FindUnseenTurnDeg(stroke.points, kCurveShare * errorMm));
  }
  std::vector<StrokePoint> curve;
  const auto points = GetDrawnPoints(stroke, coarse, curve);
  return DrawAtRest(stroke, DropUnseenPoints(points, (1.0 - kCurveShare) * errorMm), coarse);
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

// Where the eraser touched a stroke
struct TouchedInk {
  Point2D place;           // The middle of the ink there: the capsule's, not the line's
  double radiusMm = 0.0;   // Half the thickness of the ink there
};

double Distance(Point2D a, Point2D b) { return std::hypot(a.x - b.x, a.y - b.y); }

Point2D Between(Point2D a, Point2D b, double t) {
  return Point2D(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
}

// The spot on the line from `a` to `b` that is nearest to `p`, from 0 (a) to 1 (b)
double FindNearest(Point2D p, Point2D a, Point2D b) {
  const double dx = b.x - a.x, dy = b.y - a.y;
  return NearestOnSegment(p.x - a.x, p.y - a.y, dx, dy, dx * dx + dy * dy);
}

double DistanceToPath(Point2D p, Point2D from, Point2D to) {
  return Distance(p, Between(from, to, FindNearest(p, from, to)));
}

// Finds where the eraser, moving between two places, touches one capsule
std::optional<TouchedInk> TouchCapsule(const CapsuleInstance& c, Point2D from, Point2D to,
                                       double eraserMm) {
  if ((c.colorRgba >> 24) == 0 && (c.colorRgbaEnd >> 24) == 0) return std::nullopt;  // Invisible

  // Most capsules are far away
  const double reach = eraserMm + std::max(c.radii.x, c.radii.y);
  if (std::min(from.x, to.x) - reach > std::max(c.pointA.x, c.pointB.x) ||
      std::max(from.x, to.x) + reach < std::min(c.pointA.x, c.pointB.x) ||
      std::min(from.y, to.y) - reach > std::max(c.pointA.y, c.pointB.y) ||
      std::max(from.y, to.y) + reach < std::min(c.pointA.y, c.pointB.y)) {
    return std::nullopt;
  }

  // The gap between eraser and ink has one lowest spot along the capsule. Close in on it.
  const Point2D a(c.pointA.x, c.pointA.y), b(c.pointB.x, c.pointB.y);
  const auto radiusAt = [&](double t) { return c.radii.x + (c.radii.y - c.radii.x) * t; };
  const auto gapAt = [&](double t) {
    return DistanceToPath(Between(a, b, t), from, to) - radiusAt(t) - eraserMm;
  };
  double low = 0.0, high = 1.0;
  for (int i = 0; i < 24; ++i) {
    const double third = (high - low) / 3.0;
    if (gapAt(low + third) <= gapAt(high - third)) {
      high -= third;
    } else {
      low += third;
    }
  }
  const double t = (low + high) / 2.0;
  if (gapAt(t) > 0.0) return std::nullopt;
  return TouchedInk{Between(a, b, t), radiusAt(t)};
}

// A stretch of a stroke. 2.5 is halfway between its points 2 and 3.
struct Stretch {
  double start = 0.0;
  double end = 0.0;
};

Point2D PlaceAt(const std::vector<StrokePoint>& points, double at) {
  const size_t i = std::min(static_cast<size_t>(at), points.size() - 1);
  if (i + 1 == points.size()) return points[i];
  return Between(points[i], points[i + 1], at - static_cast<double>(i));
}

double FindNearestOnLine(const std::vector<StrokePoint>& points, Point2D p) {
  double nearest = 0.0;
  double shortest = Distance(p, points[0]);
  for (size_t i = 0; i + 1 < points.size(); ++i) {
    const double t = FindNearest(p, points[i], points[i + 1]);
    const double distance = Distance(p, Between(points[i], points[i + 1], t));
    if (distance >= shortest) continue;
    shortest = distance;
    nearest = static_cast<double>(i) + t;
  }
  return nearest;
}

// The stretch of the line whose ink the eraser removes where it touched `ink`. Ink can lie beside
// the line, like a shadow or a note, so the eraser is moved over by as much before it cuts the line.
Stretch FindErased(const std::vector<StrokePoint>& points, const TouchedInk& ink, Point2D from,
                   Point2D to, double eraserMm) {
  const double middle = FindNearestOnLine(points, ink.place);
  const Point2D onLine = PlaceAt(points, middle);
  const double dx = onLine.x - ink.place.x, dy = onLine.y - ink.place.y;
  const Point2D start(from.x + dx, from.y + dy), end(to.x + dx, to.y + dy);
  const double reach = eraserMm + ink.radiusMm;
  const auto isErased = [&](double at) {
    return DistanceToPath(PlaceAt(points, at), start, end) <= reach;
  };

  // Out from the middle, point by point, until the line leaves the eraser
  const auto findEdge = [&](double inside, double outside) {
    for (int i = 0; i < 24; ++i) {
      const double half = (inside + outside) / 2.0;
      (isErased(half) ? inside : outside) = half;
    }
    return inside;
  };
  const double last = static_cast<double>(points.size() - 1);
  Stretch erased{middle, middle};
  while (erased.start > 0.0) {
    const double next = std::ceil(erased.start) - 1.0;
    if (!isErased(next)) {
      erased.start = findEdge(erased.start, next);
      break;
    }
    erased.start = next;
  }
  while (erased.end < last) {
    const double next = std::floor(erased.end) + 1.0;
    if (!isErased(next)) {
      erased.end = findEdge(erased.end, next);
      break;
    }
    erased.end = next;
  }
  return erased;
}

// The points from one spot on the line to another, with all their pen data
std::vector<StrokePoint> CopyStretch(const std::vector<StrokePoint>& points, Stretch part) {
  const auto pointAt = [&](double at) {
    const size_t i = static_cast<size_t>(at);
    const double t = at - static_cast<double>(i);
    return t > 0.0 ? PointBetween(points[i], points[i + 1], t) : points[i];
  };
  std::vector<StrokePoint> piece = {pointAt(part.start)};
  for (double at = std::floor(part.start) + 1.0; at < part.end; at += 1.0) {
    piece.push_back(points[static_cast<size_t>(at)]);
  }
  piece.push_back(pointAt(part.end));
  return piece;
}

}  // namespace

bool Touches(const Stroke& stroke, Point2D from, Point2D to, double radiusMm,
             const InkingConfig& settings) {
  const Ink ink = Draw(stroke, settings);
  return std::any_of(ink.capsules.begin(), ink.capsules.end(), [&](const CapsuleInstance& c) {
    return TouchCapsule(c, from, to, radiusMm).has_value();
  });
}

std::vector<Stroke> Erase(const Stroke& stroke, Point2D from, Point2D to, double radiusMm,
                          const InkingConfig& settings) {
  std::vector<Stretch> erased;
  for (const CapsuleInstance& c : Draw(stroke, settings).capsules) {
    const auto ink = TouchCapsule(c, from, to, radiusMm);
    if (!ink) continue;
    if (stroke.points.size() == 1) return {};  // A dot is either gone or not
    erased.push_back(FindErased(stroke.points, *ink, from, to, radiusMm));
  }
  if (erased.empty()) return {stroke};

  // What is left lies between the erased stretches
  std::sort(erased.begin(), erased.end(),
            [](const Stretch& a, const Stretch& b) { return a.start < b.start; });
  const double last = static_cast<double>(stroke.points.size() - 1);
  erased.push_back({last, last});
  std::vector<Stroke> result;
  double start = 0.0;
  for (const Stretch& gap : erased) {
    constexpr double kShortest = 1e-6;  // Less than this is only rounding
    if (gap.start - start > kShortest) {
      Stroke& part = result.emplace_back();
      part.brush = stroke.brush;
      part.points = CopyStretch(stroke.points, {start, gap.start});
      part.endTimeSec = stroke.endTimeSec;
    }
    start = std::max(start, gap.end);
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

std::vector<Stroke> MakeStrokes(const InkPath& centerline, const Brush& brush,
                                double toleranceMm) {
  std::vector<Stroke> strokes;
  for (const auto& line : SplitIntoLines(centerline, toleranceMm)) {
    strokes.push_back(MakeStroke(line, brush));
  }
  return strokes;
}

std::vector<ShapeDefinition> MakeShapes(const InkPath& outline, double toleranceMm) {
  return FindFilledShapes(outline, toleranceMm);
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
