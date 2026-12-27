/**
 * @file src/pipelines/capsule/brush_capsule_builder.cpp
 * @brief Draws a stroke with a brush: turns its coats into capsules for the GPU.
 *
 * CapsuleBuilder::BuildBrushInstances at the bottom is the way in. In order:
 *
 *   1. No coats to paint (a tap, a plain or a dashed line)?  Draw it as a plain line, and stop.
 *   2. Resample       add points where a brush's waves need more than the pen gave
 *   3. MeasureSpots   at every point: how far along, how fast, which way, how old
 *   4. Paint          each coat, bottom first:
 *                       PaintLine    a round line       one capsule from each point to the next
 *                       PaintNib     a flat nib         the nib's shape, at every point
 *                       PaintLead    a pencil           the side of the lead, close together
 *                       PaintStamps  separate marks     one shape every so often
 *   5. WeaveStrands   puts coats that cross over and under each other in the right order
 *
 * All four ask LookAt how the coat looks at a spot: where, how thick, which colour. That is where
 * the coat's rules (brush_modulator.hpp) come in.
 */

#include <algorithm>
#include <cmath>
#include <vector>

#include "engine/brush/brush_modulator.hpp"
#include "engine/stylus_dynamics.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio {
namespace {

// -------------------------------------------------------------------------------------------------
// Preparing the line
// -------------------------------------------------------------------------------------------------

// Spacing along the path that a brush's lines need; 0 means the stroke's own points are enough.
// Waves are only as smooth as the points they are evaluated at, and a fast stroke has few.
double BrushStepMm(const Brush& brush) {
  const double width = std::max(brush.widthMm, 0.1f);
  double step = 0.0;
  const auto need = [&](double s) { step = step == 0.0 ? s : std::min(step, s); };
  for (const auto& coat : brush.coats) {
    if (coat.paintMethod != PaintMethod::Line) continue;
    if (coat.nib.shape != NibShape::Round) {
      need(0.25 * width * coat.widthScale /
           std::max(coat.nib.aspectRatio, 1.0f));  // stamps must overlap
    }
    for (const auto& mod : coat.modulators) {
      if (mod.waveform == ModulatorWaveform::TravelingWaveJelly) {
        need(0.25 * width);
      } else if (mod.source == ModulatorSource::ArcLength) {
        const double period = mod.periodInBrushSizes > 0.0f ? mod.periodInBrushSizes * width
                              : mod.frequency > 0.0f        ? 1.0 / mod.frequency
                                                            : 0.0;
        if (period > 0.0) need(period / 16.0);
      }
    }
  }
  return step == 0.0 ? 0.0 : std::max(step, 0.1);
}

// The same line with a point at least every `stepMm`, and never more than kMaxPoints in all.
std::vector<StrokePoint> Resample(std::span<const StrokePoint> points, double stepMm) {
  constexpr double kMaxPoints = 40000.0;
  double total = 0.0;
  for (size_t i = 1; i < points.size(); ++i) {
    total += std::hypot(points[i].x - points[i - 1].x, points[i].y - points[i - 1].y);
  }
  stepMm = std::max(stepMm, total / kMaxPoints);

  std::vector<StrokePoint> out{points.front()};
  for (size_t i = 1; i < points.size(); ++i) {
    const StrokePoint &a = points[i - 1], &b = points[i];
    const int parts =
        std::max(1, static_cast<int>(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / stepMm)));
    for (int k = 1; k <= parts; ++k) {
      const float t = static_cast<float>(k) / static_cast<float>(parts);
      StrokePoint p = b;
      p.x = a.x + (b.x - a.x) * t;
      p.y = a.y + (b.y - a.y) * t;
      p.r = a.r + (b.r - a.r) * t;
      p.pressure = a.pressure + (b.pressure - a.pressure) * t;
      p.tiltX = a.tiltX + (b.tiltX - a.tiltX) * t;
      p.tiltY = a.tiltY + (b.tiltY - a.tiltY) * t;
      p.speed = a.speed + (b.speed - a.speed) * t;
      p.timestampSec = a.timestampSec + (b.timestampSec - a.timestampSec) * t;
      out.push_back(p);
    }
  }
  return out;
}

// -------------------------------------------------------------------------------------------------
// Stamp shapes
// -------------------------------------------------------------------------------------------------

// The shape for stamp number `index`: through the list once, then round again from stampRepeatFrom.
const StampShape& StampAt(const BrushCoatSpec& coat, size_t index) {
  const size_t count = coat.stamps.size();
  if (index < count) return coat.stamps[index];
  const size_t from =
      static_cast<size_t>(std::clamp(coat.stampRepeatFrom, 0, static_cast<int>(count) - 1));
  return coat.stamps[from + (index - count) % (count - from)];
}

// The value at `t`, 0 to 1, between b and c on a smooth curve through a, b, c and d (Catmull-Rom).
float CurveThrough(float a, float b, float c, float d, float t) {
  return 0.5f * (2.0f * b + (c - a) * t + (2.0f * a - 5.0f * b + 4.0f * c - d) * t * t +
                 (3.0f * b - a - 3.0f * c + d) * t * t * t);
}

// -------------------------------------------------------------------------------------------------
// Weaving
// -------------------------------------------------------------------------------------------------

// A stamp of a coat that is woven with another: where its pieces start, and how high it lies.
struct WovenStamp {
  size_t begin = 0;
  float depth = 0.0f;
};
using WovenStrand = std::vector<WovenStamp>;

// Puts the pieces of neighbouring coats in a new order, so that they cross over and under each
// other: the first stamp of every strand, lowest first, then the second of every strand, and so on.
// The strands are the last thing in `pieces`. Empties `strands`.
void WeaveStrands(std::vector<WovenStrand>& strands, std::vector<CapsuleInstance>& pieces) {
  // The capsules of one stamp: from begin up to, not including, end.
  struct Range {
    size_t begin, end;
    float depth;
  };

  // Walk backwards to find where each stamp ends: where the next one starts
  std::vector<std::vector<Range>> ranges(strands.size());
  size_t end = pieces.size();
  size_t longest = 0;
  for (size_t s = strands.size(); s-- > 0;) {
    ranges[s].resize(strands[s].size());
    longest = std::max(longest, strands[s].size());
    for (size_t i = strands[s].size(); i-- > 0;) {
      ranges[s][i] = {strands[s][i].begin, end, strands[s][i].depth};
      end = strands[s][i].begin;
    }
  }

  std::vector<CapsuleInstance> ordered;
  ordered.reserve(pieces.size() - end);
  std::vector<Range> level;  // The stamps that lie at the same place
  for (size_t i = 0; i < longest; ++i) {
    level.clear();
    for (const auto& strand : ranges) {
      if (i < strand.size()) level.push_back(strand[i]);
    }
    std::stable_sort(level.begin(), level.end(),
                     [](const Range& a, const Range& b) { return a.depth < b.depth; });
    for (const Range& r : level)
      ordered.insert(ordered.end(), pieces.begin() + r.begin, pieces.begin() + r.end);
  }
  std::copy(ordered.begin(), ordered.end(), pieces.begin() + end);
  strands.clear();
}

// Draws one stamp shape at `center` with its x axis along `dir`. `scale` turns the shape's x and y
// into mm, and `radiusScale` its thickness.
void EmitStamp(const StampShape& shape, CapsuleVec2 center, CapsuleVec2 dir, CapsuleVec2 scale,
               float radiusScale, uint32_t color, std::vector<CapsuleInstance>& out) {
  constexpr int kPartsPerCurve = 6;  // Straight pieces between two points of a curved path

  // From the shape's own axes to the page
  const auto place = [&](float x, float y) {
    const float along = x * scale.x, across = y * scale.y;
    return CapsuleVec2{center.x + dir.x * along - dir.y * across,
                       center.y + dir.y * along + dir.x * across};
  };
  const auto line = [&](const StampPoint& a, const StampPoint& b) {
    CapsuleInstance piece{};
    piece.pointA = place(a.x, a.y);
    piece.pointB = place(b.x, b.y);
    piece.radii = {a.radius * radiusScale, b.radius * radiusScale};
    piece.colorRgba = color;
    piece.colorRgbaEnd = color;
    out.push_back(piece);
  };

  for (const StampPath& path : shape.paths) {
    const std::vector<StampPoint>& points = path.points;
    // A single point is a dot
    if (points.size() == 1) line(points[0], points[0]);

    for (size_t i = 0; i + 1 < points.size(); ++i) {
      const StampPoint& from = points[i];
      const StampPoint& to = points[i + 1];
      if (!path.curved) {
        line(from, to);
        continue;
      }
      // The points on either side decide how the curve bends; the ends use themselves
      const StampPoint& before = points[i > 0 ? i - 1 : 0];
      const StampPoint& after = points[std::min(i + 2, points.size() - 1)];
      StampPoint last = from;
      for (int k = 1; k <= kPartsPerCurve; ++k) {
        const float t = static_cast<float>(k) / kPartsPerCurve;
        const StampPoint next{CurveThrough(before.x, from.x, to.x, after.x, t),
                              CurveThrough(before.y, from.y, to.y, after.y, t),
                              from.radius + (to.radius - from.radius) * t};
        line(last, next);
        last = next;
      }
    }
  }
}
// -------------------------------------------------------------------------------------------------
// Painting
// -------------------------------------------------------------------------------------------------

// Draws one stroke with one brush: measures it once, then paints each coat. Lives only for that
// call.
class BrushPainter {
  // One place on the line, with everything measured there.
  struct Spot {
    double x = 0.0;
    double y = 0.0;
    float radius = 0.0f;  // Half the line's thickness, mm
    CapsuleVec2 along;    // The way the pen was moving, 1 long
    CapsuleVec2 tilt;     // How far the pen leans along x and y, radians
    double timestampSec = 0.0;
    PointContext context;  // What the coat's rules can react to
  };

  // How a coat looks at a spot, with all its rules applied.
  struct Look {
    CapsuleVec2 center;
    float radius = 0.0f;
    uint32_t color = 0;  // From the two below
    ColorRgba fullColor;
    float opacity = 1.0f;
    EvaluatedMods mods;
  };

  const Brush& m_brush;
  double m_nowSec;
  float m_sinceStrokeEndSec = 0.0f;  // 0 while the pen is down
  std::vector<Spot> m_spots;         // One per point of the line
  float m_length = 0.0f;             // Of the whole line, mm
  float m_widestTilt = 1.0f;         // How many times as thick a fully tilted pen made the line
  std::vector<CapsuleInstance>& m_out;

  // Seconds since a point was drawn. Points without a time count as old: they have settled.
  float AgeOf(double timestampSec) const {
    constexpr float kSettledSec = 10.0f;
    const bool known = timestampSec > 0.0 && m_nowSec >= timestampSec;
    return known ? static_cast<float>(m_nowSec - timestampSec) : kSettledSec;
  }

  // Step 3. Fills m_spots and m_length.
  void MeasureSpots(std::span<const StrokePoint> points, const InkingConfig* tiltConfig) {
    // Tilt is measured with the caller's settings; without them there is none. As in the engine,
    // either the settings or the brush can switch it on.
    InkingConfig tilt = tiltConfig ? *tiltConfig : InkingConfig{};
    tilt.dynamics.useTilt = tiltConfig && (tilt.dynamics.useTilt || m_brush.useTilt);

    m_widestTilt = std::max(1.0f, tilt.dynamics.maxTiltWidthMultiplier);

    const size_t count = points.size();
    m_spots.resize(count);
    for (size_t i = 0; i < count; ++i) {
      const StrokePoint& point = points[i];
      Spot& spot = m_spots[i];
      spot.x = point.x;
      spot.y = point.y;
      // Some imported lines have no thickness: use the brush's
      spot.radius = point.r > 0.01f ? point.r : 0.5f * m_brush.widthMm;
      spot.timestampSec = point.timestampSec;
      if (tiltConfig) spot.tilt = {point.tiltX, point.tiltY};
      spot.context.pressure = point.pressure;
      spot.context.tilt = StylusDynamics::MeasureTilt(point.tiltX, point.tiltY, tilt).magnitude;
      if (i == 0) continue;

      // From the point before to this one: direction for that point, speed for this one
      const float dx = static_cast<float>(point.x - points[i - 1].x);
      const float dy = static_cast<float>(point.y - points[i - 1].y);
      const float length = std::sqrt(dx * dx + dy * dy);
      m_spots[i - 1].along =
          length > 1e-5f ? CapsuleVec2{dx / length, dy / length} : CapsuleVec2{1.0f, 0.0f};
      m_length += length;
      spot.context.arcLength = m_length;

      const double seconds = point.timestampSec - points[i - 1].timestampSec;
      const float speed = seconds > 1e-5 ? static_cast<float>(length / seconds) : 0.0f;
      spot.context.velocity = speed > 0.0f ? speed : point.speed;
    }
    // The ends have only one neighbour: copy from it
    m_spots.back().along = m_spots[count - 2].along;
    m_spots.front().context.velocity = m_spots[1].context.velocity;

    for (Spot& spot : m_spots) FinishContext(spot);
  }

  // The parts of the context that follow from the rest.
  void FinishContext(Spot& spot) const {
    constexpr float kFastMmPerSec = 1500.0f;  // At this speed the ink flows at its thinnest
    PointContext& c = spot.context;
    c.distanceRemaining = m_length - c.arcLength;
    c.progress = m_length > 1e-4f ? c.arcLength / m_length : 0.0f;
    c.travelAngle = std::atan2(spot.along.y, spot.along.x);
    c.inkFlow = 1.0f - 0.7f * std::clamp(c.velocity / kFastMmPerSec, 0.0f, 1.0f);
    c.timeSeconds = static_cast<float>(m_nowSec);
    c.timeSinceInput = AgeOf(spot.timestampSec);
    c.timeSinceStrokeEnd = m_sinceStrokeEndSec;
    c.baseWidth = m_brush.widthMm;
  }

  // The spot at `distance` mm along the line, which lies between spots i and i + 1.
  Spot SpotBetween(size_t i, float distance, uint32_t stampIndex) const {
    const Spot& a = m_spots[i];
    const Spot& b = m_spots[i + 1];
    const float length = b.context.arcLength - a.context.arcLength;
    const float t =
        length > 1e-5f ? std::clamp((distance - a.context.arcLength) / length, 0.0f, 1.0f) : 0.0f;
    const auto mix = [t](auto from, auto to) { return from + (to - from) * t; };

    Spot spot;
    spot.x = mix(a.x, b.x);
    spot.y = mix(a.y, b.y);
    spot.radius = mix(a.radius, b.radius);
    spot.along = {mix(a.along.x, b.along.x), mix(a.along.y, b.along.y)};
    spot.tilt = {mix(a.tilt.x, b.tilt.x), mix(a.tilt.y, b.tilt.y)};
    spot.timestampSec = mix(a.timestampSec, b.timestampSec);
    spot.context.pressure = mix(a.context.pressure, b.context.pressure);
    spot.context.tilt = mix(a.context.tilt, b.context.tilt);
    spot.context.velocity = mix(a.context.velocity, b.context.velocity);
    spot.context.arcLength = distance;
    spot.context.stampIndex = static_cast<float>(stampIndex);
    FinishContext(spot);
    return spot;
  }

  // Works out the look: the rules first, then thickness, place and color.
  Look LookAt(const BrushCoatSpec& coat, const Spot& spot) const {
    Look look;
    look.mods = ModulatorEvaluator::EvaluateCoatModulators(coat, spot.context);
    look.radius = spot.radius * coat.widthScale * look.mods.radiusScale;

    // Moved sideways from the line (a quarter turn from the way it runs), then across the page
    const float side = look.mods.lateralOffset;
    look.center = {static_cast<float>(spot.x) - spot.along.y * side + look.mods.worldOffsetX,
                   static_cast<float>(spot.y) + spot.along.x * side + look.mods.worldOffsetY};

    float alpha = 1.0f;
    look.fullColor = ModulatorEvaluator::ComputeCoatColor(
        coat, m_brush.color, look.mods.hueShiftDeg, look.mods.lightnessShift, alpha);
    look.opacity = alpha * look.mods.opacityScale;
    look.color = PackPremultipliedGpuColor(look.fullColor, look.opacity);
    return look;
  }

  // A round line. Each capsule blends from the look at one point to the look at the next.
  void PaintLine(const BrushCoatSpec& coat) {
    Look from = LookAt(coat, m_spots.front());
    for (size_t i = 1; i < m_spots.size(); ++i) {
      const Look to = LookAt(coat, m_spots[i]);
      m_out.push_back({from.center, to.center, {from.radius, to.radius}, from.color, to.color});
      from = to;
    }
  }

  // A flat nib: its shape, put down at every point. The points are close enough to overlap (see
  // BrushStepMm), so together they form a line that is thick one way and thin the other.
  void PaintNib(const BrushCoatSpec& coat) {
    for (const Spot& spot : m_spots) {
      const Look look = LookAt(coat, spot);
      const float angle =
          coat.nib.angleRad + (coat.nib.followPath ? spot.context.travelAngle : 0.0f);
      const float cosine = std::cos(angle), sine = std::sin(angle);

      // A capsule in the nib's own directions: u along its long side, v across it
      const auto bar = [&](float u0, float v0, float u1, float v1, float r0, float r1) {
        const auto place = [&](float u, float v) {
          return CapsuleVec2{look.center.x + cosine * u - sine * v,
                             look.center.y + sine * u + cosine * v};
        };
        m_out.push_back({place(u0, v0), place(u1, v1), {r0, r1}, look.color, look.color});
      };

      const float longHalf = look.radius;
      const float shortHalf = longHalf / std::max(coat.nib.aspectRatio, 1.0f);
      switch (coat.nib.shape) {
        case NibShape::Oval: {
          // From the middle out to both ends, in pieces that get thinner the way an ellipse does
          constexpr float kAt[] = {0.0f, 0.4f, 0.7f, 0.88f};
          float u0 = 0.0f, r0 = shortHalf;
          for (int k = 1; k <= 4; ++k) {
            const float u1 = k < 4 ? kAt[k] * longHalf : longHalf - 0.25f * shortHalf;
            const float r1 =
                k < 4 ? shortHalf * std::sqrt(1.0f - kAt[k] * kAt[k]) : 0.25f * shortHalf;
            bar(u0, 0.0f, u1, 0.0f, r0, r1);
            bar(-u0, 0.0f, -u1, 0.0f, r0, r1);
            u0 = u1;
            r0 = r1;
          }
          break;
        }
        case NibShape::Square: {
          // A rectangle with rounded corners: lines side by side to fill it, one across each end
          const float corner = std::max(coat.nib.roundness, 0.12f) * shortHalf;
          const float u = longHalf - corner, v = shortHalf - corner;
          const int lines =
              v > 1e-4f ? std::min(12, static_cast<int>(std::ceil(v / (0.8f * corner))) + 1) : 1;
          for (int k = 0; k < lines; ++k) {
            const float at = lines > 1 ? -v + 2.0f * v * k / (lines - 1) : 0.0f;
            bar(-u, at, u, at, corner, corner);
          }
          bar(-u, -v, -u, v, corner, corner);
          bar(u, -v, u, v, corner, corner);
          break;
        }
        case NibShape::Chisel:
        case NibShape::Round:  // Not painted here
          // One blade with rounded ends
          bar(shortHalf - longHalf, 0.0f, longHalf - shortHalf, 0.0f, shortHalf, shortHalf);
          break;
      }
    }
  }

  // The lead of a pencil: where it touches the paper, put down again and again as it moves. Each
  // one is faint, and where they overlap they add up to a line.
  void PaintLead(const BrushCoatSpec& coat) {
    const PencilLead& lead = coat.lead;
    const float leanRange = std::max(lead.widestAtRad - lead.wideFromRad, 0.01f);
    // Never more than this many in one stroke
    constexpr float kMostTouches = 40000.0f;
    const float leastStep = std::max(0.02f * m_brush.widthMm, m_length / kMostTouches);

    size_t i = 0;  // The lead is between spots i and i + 1
    uint32_t touch = 0;
    for (float distance = 0.0f; distance <= m_length; ++touch) {
      while (i + 2 < m_spots.size() && m_spots[i + 1].context.arcLength < distance) ++i;
      Spot spot = SpotBetween(i, distance, touch);
      // The lead gets wider in its own way, so take out what tilt did to the thickness of the line
      spot.radius /= 1.0f + spot.context.tilt * (m_widestTilt - 1.0f);
      const Look look = LookAt(coat, spot);

      // How much of the side lies on the paper: 0 only the tip, 1 all of it
      const float lean = std::hypot(spot.tilt.x, spot.tilt.y);
      const float share = std::clamp((lean - lead.wideFromRad) / leanRange, 0.0f, 1.0f);
      const float side = share * share * (3.0f - 2.0f * share);  // Starts and stops gently
      const float reach = lean > 0.0f ? side * lead.sideRatio * m_brush.widthMm / lean : 0.0f;
      const CapsuleVec2 farEnd{look.center.x + spot.tilt.x * reach,
                               look.center.y + spot.tilt.y * reach};

      // Lying on its side, the same pressure is spread over more paper
      const float pressure = spot.context.pressure;
      const float graphite = lead.darkness * lead.GetFlow() * (0.05f + pressure * pressure) *
                             (1.0f - 0.35f * side) * look.opacity;
      const auto colorFor = [&](float amount) {
        return PackPremultipliedGpuColor(look.fullColor, 1.0f - std::exp(-amount));
      };
      m_out.push_back({look.center,
                       farEnd,
                       {look.radius, look.radius},
                       colorFor(graphite),
                       colorFor(graphite * (1.0f - lead.fade * side))});

      // Close enough together that the single touches cannot be seen
      distance += std::max(0.35f * look.radius, leastStep);
    }
  }

  // Which way a stamp points, 1 long.
  static CapsuleVec2 DirectionOf(const BrushCoatSpec& coat, CapsuleVec2 along,
                                 uint32_t stampIndex) {
    const CapsuleVec2 across{-along.y, along.x};
    CapsuleVec2 direction;
    switch (coat.stampDirection) {
      case StampDirection::FollowTangent:
        direction = along;
        break;
      case StampDirection::PerpendicularAlternate:
        direction = stampIndex % 2 == 0 ? across : CapsuleVec2{-across.x, -across.y};
        break;
      case StampDirection::GravityDown:
        direction = {0.0f, 1.0f};
        break;
      case StampDirection::FixedAngle:
        direction = {0.7071f, 0.7071f};
        break;
      case StampDirection::NormalHangDown:
        // y grows downwards, so the lower side is the one with y above 0
        direction = across.y < 0.0f ? CapsuleVec2{-across.x, -across.y} : across;
        break;
    }
    if (coat.stampAngleRad == 0.0f) return direction;
    const float cosine = std::cos(coat.stampAngleRad), sine = std::sin(coat.stampAngleRad);
    return {direction.x * cosine - direction.y * sine, direction.x * sine + direction.y * cosine};
  }

  // Separate marks. If the coat is woven, `strand` receives where each of them starts.
  void PaintStamps(const BrushCoatSpec& coat, WovenStrand* strand) {
    const float width = m_brush.widthMm;
    const float gap =
        std::max(coat.stampGapRatio > 0.0f ? coat.stampGapRatio * width : coat.stampGapMm, 0.4f);

    size_t i = 0;  // The stamp lies between spots i and i + 1
    uint32_t stampIndex = 0;
    for (float distance = 0.5f * gap; distance < m_length; distance += gap, ++stampIndex) {
      // Keep the ends of the line empty, if the coat asks for it
      if (distance < coat.startSkipBrushSizes * width) continue;
      if (m_length - distance < coat.endSkipBrushSizes * width) continue;
      while (i + 2 < m_spots.size() && m_spots[i + 1].context.arcLength < distance) ++i;

      const Spot spot = SpotBetween(i, distance, stampIndex);
      const Look look = LookAt(coat, spot);
      const CapsuleVec2 direction = DirectionOf(coat, spot.along, stampIndex);
      if (strand) strand->push_back({m_out.size(), look.mods.depth});

      if (!coat.stamps.empty()) {
        // The shape is measured in line widths: this is one of them, in mm
        const float unit = 2.0f * look.radius;
        EmitStamp(StampAt(coat, stampIndex), look.center, direction,
                  {unit * look.mods.stampLength, unit}, unit, look.color, m_out);
        continue;
      }
      // No shape of its own: one short line
      const float set =
          coat.stampLengthRatio > 0.0f ? coat.stampLengthRatio * width : coat.stampLengthMm;
      const float length = std::max(set * look.mods.stampLength, 0.1f);
      const CapsuleVec2 tip{look.center.x + direction.x * length,
                            look.center.y + direction.y * length};
      m_out.push_back({look.center,
                       tip,
                       {look.radius, look.radius * coat.radiusEndRatio},
                       look.color,
                       look.color});
    }
  }

  // True if coat `i` and the one after it cross over and under each other.
  bool WeavesWithNext(size_t i) const {
    const auto& coats = m_brush.coats;
    return i + 1 < coats.size() && coats[i].weaveWithNext &&
           coats[i].paintMethod == PaintMethod::Stamps &&
           coats[i + 1].paintMethod == PaintMethod::Stamps;
  }

 public:
  // points: at least two.
  BrushPainter(std::span<const StrokePoint> points, const Brush& brush, double nowSec,
               double strokeEndSec, const InkingConfig* tiltConfig,
               std::vector<CapsuleInstance>& out)
      : m_brush(brush), m_nowSec(nowSec), m_out(out) {
    if (strokeEndSec > 0.0 && nowSec >= strokeEndSec) {
      m_sinceStrokeEndSec = static_cast<float>(nowSec - strokeEndSec);
    }
    MeasureSpots(points, tiltConfig);
  }

  // Step 4. coatEnds, if given, receives where each coat ends in the list of capsules.
  void Paint(std::vector<uint32_t>* coatEnds) {
    std::vector<WovenStrand> strands;  // The coats of the current weave
    const size_t count = m_brush.coats.size();
    for (size_t i = 0; i < count; ++i) {
      const BrushCoatSpec& coat = m_brush.coats[i];
      if (coat.paintMethod == PaintMethod::Stamps) {
        const bool woven = WeavesWithNext(i) || (i > 0 && WeavesWithNext(i - 1));
        if (woven) strands.emplace_back();
        PaintStamps(coat, woven ? &strands.back() : nullptr);
        // That was the last coat of the weave
        if (woven && !WeavesWithNext(i)) WeaveStrands(strands, m_out);
      } else if (coat.paintMethod == PaintMethod::Lead) {
        PaintLead(coat);
      } else if (coat.nib.shape == NibShape::Round) {
        PaintLine(coat);
      } else {
        PaintNib(coat);
      }
      if (coatEnds) coatEnds->push_back(static_cast<uint32_t>(m_out.size()));
    }
    if (!coatEnds) return;
    // Woven coats are mixed together, so the first of them takes all the capsules
    for (size_t i = count; i-- > 0;) {
      if (WeavesWithNext(i)) (*coatEnds)[i] = (*coatEnds)[i + 1];
    }
  }
};

}  // namespace

// The way in. The steps are listed at the top of this file.
void CapsuleBuilder::BuildBrushInstances(std::span<const StrokePoint> points, const Brush& brush,
                                         double currentTimeSec,
                                         std::vector<CapsuleInstance>& outInstances,
                                         double strokeEndTimeSec, std::vector<uint32_t>* coatEnds,
                                         const InkingConfig* tiltConfig) {
  outInstances.clear();
  if (coatEnds) coatEnds->clear();
  if (points.empty()) return;

  // Step 1. A tapped dot, a brush without coats and a dashed or dotted line have no coats to
  // paint: they are drawn plain, the way the engine draws them while the pen is down.
  const bool broken =
      brush.pattern != StrokePattern::Solid && brush.pattern != StrokePattern::Custom;
  if (points.size() == 1 || brush.coats.empty() || broken) {
    if (brush.emitsSnow) return;  // A cloud leaves no line of its own
    BuildPatternedCapsules(points, PackPremultipliedGpuColor(brush.color), brush.pattern,
                           outInstances, 0.5 * brush.widthMm);
    if (coatEnds) coatEnds->push_back(static_cast<uint32_t>(outInstances.size()));
    return;
  }

  // Step 2
  std::vector<StrokePoint> resampled;
  if (const double step = BrushStepMm(brush); step > 0.0) {
    resampled = Resample(points, step);
    points = resampled;
  }

  // Steps 3 to 5
  BrushPainter(points, brush, currentTimeSec, strokeEndTimeSec, tiltConfig, outInstances)
      .Paint(coatEnds);
}

}  // namespace Folio
