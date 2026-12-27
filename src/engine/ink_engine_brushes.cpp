// The parts of InkEngine that need no stroke in progress: brushes, drawing data for stored
// strokes, and shape recognition. See ink_engine.cpp for the other files.

#include "engine/ink_engine.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <ink_stroke_modeler/stroke_modeler.h>

#include "engine/brush/brush_presets.hpp"
#include "engine/brush/brush_serialization.hpp"
#include "engine/physics/ink_stroke_finisher.hpp"
#include "engine/post_processing/shape_recognizer.hpp"
#include "engine/post_processing/stroke_post_processor.hpp"
#include "pipelines/vector/ink_generator.hpp"

namespace Folio {
namespace {

// The stroke as it looks long after the pen lifted: nothing left to drip, blink or wobble.
// coatEnds, if given, receives where each coat ends. Parts that have faded away are still in the
// list.
std::vector<CapsuleInstance> SettledBrushCapsules(std::span<const StrokePoint> points,
                                                  const Brush& brush,
                                                  const InkingConfig* tiltConfig,
                                                  std::vector<uint32_t>* coatEnds = nullptr) {
  std::vector<CapsuleInstance> capsules;
  if (points.empty()) return capsules;
  // Draw it as it would look an hour after it was finished
  const double ended = std::max(points.back().timestampSec, 1e-3);
  InkEngine::BuildBrushCapsules(points, brush, ended + 3600.0, capsules, ended, coatEnds,
                                tiltConfig);
  return capsules;
}

// True if the outline is simply the edge of the line, which is smaller and smoother than the
// outline of every piece of ink. Not for a dashed or dotted line: outlining its pieces puts every
// dash where it is on the screen.
bool HasCleanEdge(const Brush& brush) {
  const bool isBroken =
      brush.pattern != StrokePattern::Solid && brush.pattern != StrokePattern::Custom;
  return !isBroken && InkEngine::IsPlainPen(brush) && !brush.emitsSnow;
}

bool IsInvisible(const CapsuleInstance& c) {
  return (c.colorRgba >> 24) == 0 && (c.colorRgbaEnd >> 24) == 0;
}

// Adds the outline of the capsules to the path. Capsules that follow each other, each starting
// where the last one ended, become one smooth line. All outlines turn the same way, so where they
// overlap they join instead of cancelling out.
void AddOutline(InkPath& path, std::span<const CapsuleInstance> capsules, double toleranceMm) {
  const auto continues = [](const CapsuleInstance& a, const CapsuleInstance& b) {
    constexpr float kSame = 1e-4f;  // mm. A dash may be off by a rounding error.
    return std::abs(a.pointB.x - b.pointA.x) < kSame && std::abs(a.pointB.y - b.pointA.y) < kSame &&
           std::abs(a.radii.y - b.radii.x) < kSame;
  };
  std::vector<StrokePoint> line;
  for (size_t i = 0; i < capsules.size(); ++i) {
    const CapsuleInstance& c = capsules[i];
    if (line.empty()) line.emplace_back(c.pointA.x, c.pointA.y, c.radii.x);
    line.emplace_back(c.pointB.x, c.pointB.y, c.radii.y);
    if (i + 1 < capsules.size() && continues(c, capsules[i + 1])) continue;
    path.addPath(InkGenerator::BuildSolidRibbon(line, CapType::Round, false, toleranceMm));
    line.clear();
  }
}

// The color halfway along a capsule, with the opacity taken out of red, green and blue again.
ColorRgba MiddleColor(const CapsuleInstance& c) {
  const auto channel = [&](int shift) {
    return 0.5f *
           static_cast<float>(((c.colorRgba >> shift) & 0xFF) + ((c.colorRgbaEnd >> shift) & 0xFF));
  };
  const float alpha = channel(24);
  const auto full = [&](int shift) {
    return static_cast<uint8_t>(
        std::min(255.0f, channel(shift) * 255.0f / std::max(alpha, 1.0f) + 0.5f));
  };
  return {full(0), full(8), full(16), static_cast<uint8_t>(alpha + 0.5f)};
}

// Paper grain leaves holes in the ink, far too many to outline. The export has an even tone
// instead, as dark as the ink with its holes is on average. `grain` is how empty a hole is, 0 to 1.
constexpr float kHoleShare = 0.55f;  // How much of the paper is a hole
float ToneWithHoles(float tone, float toneInHole) {
  return tone + (toneInHole - tone) * kHoleShare;
}

// Adds one coat, which may change color and opacity along the way, as layers of plain colors.
//
// On screen a see-through coat does not get darker where it overlaps itself. A layer keeps that,
// because its opacity applies to the layer as a whole. Where the opacity changes along the stroke
// (a pencil pressed harder), the coat becomes a few layers on top of each other: the first has all
// of it, the next only what is darker than that, and so on.
void AddCoatLayers(std::span<const CapsuleInstance> capsules, CoatBlendMode blend, float grain,
                   double toleranceMm, std::vector<OutlineLayer>& layers) {
  constexpr int kMostSteps = 6;     // Of opacity
  constexpr int kSmallestStep = 6;  // Out of 255. Smaller differences do not show.
  constexpr int kSameColor = 4;     // Out of 255, for each of red, green and blue

  std::vector<ColorRgba> colors;
  colors.reserve(capsules.size());
  int lightest = 255, darkest = 0;
  for (const CapsuleInstance& c : capsules) {
    colors.push_back(MiddleColor(c));
    if (colors.back().a == 0) continue;
    lightest = std::min<int>(lightest, colors.back().a);
    darkest = std::max<int>(darkest, colors.back().a);
  }
  if (darkest == 0) return;  // Nothing to see

  const int range = darkest - lightest;
  const int steps = std::clamp(range / kSmallestStep, 1, kMostSteps);
  // Which step an opacity belongs to, from 0, the lightest
  const auto stepOf = [&](int alpha) {
    return std::min(steps - 1, (alpha - lightest) * steps / std::max(range, 1));
  };
  const auto sameColor = [](ColorRgba a, ColorRgba b) {
    return std::abs(a.r - b.r) <= kSameColor && std::abs(a.g - b.g) <= kSameColor &&
           std::abs(a.b - b.b) <= kSameColor;
  };

  float below = 0.0f;  // The opacity that the layers so far add up to
  for (int step = 0; step < steps; ++step) {
    // The middle of this step, and what this layer has to add to reach it
    const float tone = (static_cast<float>(lightest) + static_cast<float>(range) *
                                                           (static_cast<float>(step) + 0.5f) /
                                                           static_cast<float>(steps)) /
                       255.0f;
    const float wanted = ToneWithHoles(tone, tone * (1.0f - grain));
    OutlineLayer layer;
    layer.opacity = below < 1.0f ? (wanted - below) / (1.0f - below) : 0.0f;
    layer.blend = blend;
    below = wanted;

    // Neighbours of the same color go into one part. The order stays, as later ones lie on top.
    for (size_t first = 0; first < capsules.size();) {
      const auto belongs = [&](size_t i) { return colors[i].a > 0 && stepOf(colors[i].a) >= step; };
      size_t end = first + 1;
      if (belongs(first)) {
        while (end < capsules.size() && belongs(end) && sameColor(colors[first], colors[end]))
          ++end;
        ColorRgba color = colors[first];
        color.a = 255;
        // The same color again after an invisible stretch: still the same part
        if (layer.parts.empty() || !sameColor(layer.parts.back().color, color))
          layer.parts.push_back({{}, color});
        AddOutline(layer.parts.back().path, capsules.subspan(first, end - first), toleranceMm);
      }
      first = end;
    }
    layers.push_back(std::move(layer));
  }
}

// How dark the lead of a pencil makes the paper, measured at points in rows and columns. Its many
// faint touches add up where they overlap, so no single one says how dark it gets.
class LeadTones {
 private:
  double m_left = 0.0, m_top = 0.0;  // Where the first point is, mm
  double m_cell = 0.0;               // From one point to the next, mm
  int m_columns = 0, m_rows = 0;
  std::vector<float> m_tones;  // Row by row, 0 is clean paper and 1 is solid

  [[nodiscard]] float At(int x, int y) const {
    return m_tones[static_cast<size_t>(y) * static_cast<size_t>(m_columns) +
                   static_cast<size_t>(x)];
  }

  // The touches at each point, as an amount of graphite that can be added up
  void AddTouch(const CapsuleInstance& c, float softEdge) {
    const float reach = std::max(c.radii.x, c.radii.y);
    const auto column = [&](float x) { return static_cast<int>((x - m_left) / m_cell); };
    const auto row = [&](float y) { return static_cast<int>((y - m_top) / m_cell); };
    const float dx = c.pointB.x - c.pointA.x, dy = c.pointB.y - c.pointA.y;
    const float lengthSquared = dx * dx + dy * dy;
    const float startAlpha = static_cast<float>(c.colorRgba >> 24) / 255.0f;
    const float endAlpha = static_cast<float>(c.colorRgbaEnd >> 24) / 255.0f;
    for (int y = row(std::min(c.pointA.y, c.pointB.y) - reach);
         y <= row(std::max(c.pointA.y, c.pointB.y) + reach) + 1; ++y) {
      for (int x = column(std::min(c.pointA.x, c.pointB.x) - reach);
           x <= column(std::max(c.pointA.x, c.pointB.x) + reach) + 1; ++x) {
        const float px = static_cast<float>(m_left + x * m_cell) - c.pointA.x;
        const float py = static_cast<float>(m_top + y * m_cell) - c.pointA.y;
        const float t = lengthSquared > 0.0f
                            ? std::clamp((px * dx + py * dy) / lengthSquared, 0.0f, 1.0f)
                            : 0.0f;
        const float radius = c.radii.x + (c.radii.y - c.radii.x) * t;
        const float inside = radius - std::hypot(px - t * dx, py - t * dy);
        if (inside <= 0.0f) continue;
        // The lead presses less toward its edge
        const float press = std::min(inside / std::max(radius * softEdge, 1e-4f), 1.0f);
        const float alpha = (startAlpha + (endAlpha - startAlpha) * t) * press;
        m_tones[static_cast<size_t>(y) * static_cast<size_t>(m_columns) + static_cast<size_t>(x)] -=
            std::log(1.0f - std::min(alpha, 0.99f));
      }
    }
  }

 public:
  LeadTones(std::span<const CapsuleInstance> touches, const PencilLead& lead, float grain,
            float widthMm) {
    double right = -1e30, bottom = -1e30;
    m_left = m_top = 1e30;
    for (const CapsuleInstance& c : touches) {
      const double reach = std::max(c.radii.x, c.radii.y);
      m_left = std::min(m_left, std::min(c.pointA.x, c.pointB.x) - reach);
      m_top = std::min(m_top, std::min(c.pointA.y, c.pointB.y) - reach);
      right = std::max(right, std::max(c.pointA.x, c.pointB.x) + reach);
      bottom = std::max(bottom, std::max(c.pointA.y, c.pointB.y) + reach);
    }
    // Fine enough for the shape of the line, but never more points than this
    constexpr double kMostPoints = 1e6;
    m_cell = std::max(widthMm / 12.0, std::sqrt((right - m_left) * (bottom - m_top) / kMostPoints));
    // Clean paper all around, so that every outline closes
    m_left -= 2.0 * m_cell;
    m_top -= 2.0 * m_cell;
    m_columns = static_cast<int>((right - m_left) / m_cell) + 4;
    m_rows = static_cast<int>((bottom - m_top) / m_cell) + 4;
    m_tones.assign(static_cast<size_t>(m_columns) * static_cast<size_t>(m_rows), 0.0f);

    for (const CapsuleInstance& c : touches) AddTouch(c, lead.GetSoftEdge());
    // More graphite makes less and less difference, and a hole in the paper takes little of it
    const float inHole = 1.0f - std::min(grain * lead.GetHoles(), 1.0f);
    for (float& amount : m_tones) {
      amount = lead.GetDarkest() *
               ToneWithHoles(1.0f - std::exp(-amount), 1.0f - std::exp(-amount * inHole));
    }
  }

  [[nodiscard]] float GetDarkest() const {
    return *std::max_element(m_tones.begin(), m_tones.end());
  }

  // The outline of everything that is darker than `tone`
  [[nodiscard]] InkPath Outline(float tone, double toleranceMm) const {
    // Between four neighboring points the outline is a straight line from one side to another. A
    // side has a number, so that the lines of all these squares can be joined up.
    std::unordered_map<int, int> next;  // From where a line starts to where it ends
    constexpr int kCornerX[] = {0, 1, 1, 0}, kCornerY[] = {0, 0, 1, 1};
    // A side is above or left of a point: twice the number of that point, and one more for left
    const auto side = [&](int x, int y, int which) {
      const int point = (y + (which == 2)) * m_columns + x + (which == 1);
      return 2 * point + (which == 1 || which == 3);
    };
    for (int y = 0; y + 1 < m_rows; ++y) {
      for (int x = 0; x + 1 < m_columns; ++x) {
        const auto isDark = [&](int i) {
          return At(x + kCornerX[i & 3], y + kCornerY[i & 3]) > tone;
        };
        // Going around the square: from each side where the dark ends, back to where it began
        for (int i = 0; i < 4; ++i) {
          if (!isDark(i) || isDark(i + 1)) continue;
          int began = i + 3;
          while (isDark(began)) --began;
          next[side(x, y, i)] = side(x, y, began & 3);
        }
      }
    }

    // Where on that side the tone is exactly this one
    const auto place = [&](int number) {
      const int x = number / 2 % m_columns, y = number / 2 / m_columns;
      const bool goesDown = number % 2 == 1;
      const float a = At(x, y), b = At(x + !goesDown, y + goesDown);
      const double share = (tone - a) / (b - a);
      return Point2D{m_left + (x + (goesDown ? 0.0 : share)) * m_cell,
                     m_top + (y + (goesDown ? share : 0.0)) * m_cell};
    };
    InkPath path;
    while (!next.empty()) {
      std::vector<StrokePoint> loop;
      for (auto at = next.begin(); at != next.end();) {
        const Point2D point = place(at->first);
        loop.emplace_back(point.x, point.y, 1.0f);
        const int end = at->second;
        next.erase(at);
        at = next.find(end);
      }
      // Most of these points lie on a straight line, or nearly
      loop = StrokePostProcessor::Simplify(
          loop, static_cast<float>(std::max(toleranceMm, 0.1 * m_cell)), 90.0f, 1.0f);
      if (loop.size() < 3) continue;
      path.moveTo(loop.front().x, loop.front().y);
      for (size_t i = 1; i < loop.size(); ++i) path.lineTo(loop[i].x, loop[i].y);
      path.close();
    }
    return path;
  }
};

// Adds the coat of a pencil as a few layers on top of each other, each a little smaller and darker.
void AddLeadLayers(std::span<const CapsuleInstance> touches, const PencilLead& lead, float grain,
                   float widthMm, double toleranceMm, std::vector<OutlineLayer>& layers) {
  constexpr int kSteps = 8;  // Of darkness
  if (touches.empty()) return;
  const LeadTones tones(touches, lead, grain, widthMm);
  // The most solid touch says the most about the color
  ColorRgba color = MiddleColor(*std::max_element(
      touches.begin(), touches.end(), [](const CapsuleInstance& a, const CapsuleInstance& b) {
        return (a.colorRgba >> 24) < (b.colorRgba >> 24);
      }));
  color.a = 255;

  const float darkest = tones.GetDarkest();
  float below = 0.0f;  // How dark the layers so far are together
  for (int step = 0; step < kSteps; ++step) {
    const float from = darkest * (static_cast<float>(step) + 0.5f) / kSteps;
    const float wanted = darkest * static_cast<float>(step + 1) / kSteps;
    OutlineLayer layer;
    layer.opacity = (wanted - below) / std::max(1.0f - below, 0.01f);
    layer.parts.push_back({tones.Outline(from, toleranceMm), color});
    layers.push_back(std::move(layer));
    below = wanted;
  }
}

}  // namespace

// True if the brush only paints the line itself: one round, unbroken coat at the line's own width,
// with nothing moving, offsetting or reshaping it. Its outline is then simply the line's edge.
bool InkEngine::IsPlainPen(const Brush& brush) noexcept {
  if (brush.coats.empty()) return true;
  if (brush.coats.size() != 1) return false;
  const BrushCoatSpec& c = brush.coats.front();
  return c.paintMethod == PaintMethod::Line && c.nib.shape == NibShape::Round &&
         c.modulators.empty() && c.widthScale == 1.0f && c.radiusEndRatio == 1.0f &&
         c.lateralOffsetMm == 0.0f && c.lateralOffsetRatio == 0.0f && c.worldOffsetX == 0.0f &&
         c.worldOffsetXRatio == 0.0f && c.worldOffsetY == 0.0f && c.worldOffsetYRatio == 0.0f &&
         c.startSkipBrushSizes == 0.0f && c.endSkipBrushSizes == 0.0f;
}

// Brushes: these hand on to the brush code, so a host only needs InkEngine
std::vector<Brush> InkEngine::GetBuiltInBrushPresets() { return BuiltInBrushes(); }

Brush InkEngine::GetBrushPreset(BrushPreset preset) { return BuiltInBrush(preset); }

std::string InkEngine::SaveBrush(const Brush& brush) { return SerializeBrush(brush); }

std::optional<Brush> InkEngine::LoadBrush(std::string_view text) { return ParseBrush(text); }

// What a stored stroke looks like at currentTimeSec; live effects move as that time goes on
void InkEngine::BuildBrushCapsules(std::span<const StrokePoint> points, const Brush& brush,
                                   double currentTimeSec,
                                   std::vector<CapsuleInstance>& outInstances,
                                   double strokeEndTimeSec, std::vector<uint32_t>* coatEnds,
                                   const InkingConfig* tiltConfig) {
  CapsuleBuilder::BuildBrushInstances(points, brush, currentTimeSec, outInstances, strokeEndTimeSec,
                                      coatEnds, tiltConfig);
}

// For erasing and selecting. See core/stroke_collision.hpp.
std::vector<Segment1D> InkEngine::BuildHitTestSegments(const std::vector<StrokePoint>& points) {
  return InkStrokeFinisher::BuildCollisionSegments(points);
}

// Builds the stroke's capsules to measure them, so keep the result instead of asking every frame.
BoundingBox2D InkEngine::ComputeBrushBounds(std::span<const StrokePoint> points, const Brush& brush,
                                            const InkingConfig* tiltConfig) {
  // A box around both round ends of every capsule
  BoundingBox2D box;
  bool first = true;
  for (const CapsuleInstance& c : SettledBrushCapsules(points, brush, tiltConfig)) {
    if (IsInvisible(c)) continue;
    for (const auto& [p, r] : {std::pair{c.pointA, c.radii.x}, std::pair{c.pointB, c.radii.y}}) {
      const BoundingBox2D end(p.x - r, p.y - r, p.x + r, p.y + r);
      box = first ? end
                  : BoundingBox2D(std::min(box.x0, end.x0), std::min(box.y0, end.y0),
                                  std::max(box.x1, end.x1), std::max(box.y1, end.y1));
      first = false;
    }
  }
  return box;
}

// Two ways: the clean edge of the line where possible, else the outline of everything it draws.
InkPath InkEngine::BuildBrushOutline(std::span<const StrokePoint> points, const Brush& brush,
                                     const InkingConfig* config, CapType capType,
                                     bool isClosedShape) {
  const double toleranceMm = config ? config->vectorExport.toleranceMm : kDefaultOutlineToleranceMm;
  if (HasCleanEdge(brush)) {
    return InkGenerator::GenerateStroke({points.begin(), points.end()}, capType,
                                        StrokePattern::Solid, isClosedShape, toleranceMm);
  }
  std::vector<CapsuleInstance> capsules = SettledBrushCapsules(points, brush, config);
  std::erase_if(capsules, IsInvisible);
  InkPath path;
  AddOutline(path, capsules, toleranceMm);
  return path;
}

// The same two ways, but keeping the coats and their colors apart.
std::vector<OutlineLayer> InkEngine::BuildBrushOutlineLayers(std::span<const StrokePoint> points,
                                                             const Brush& brush,
                                                             const InkingConfig* config,
                                                             CapType capType, bool isClosedShape) {
  std::vector<uint32_t> coatEnds;
  const std::vector<CapsuleInstance> capsules =
      SettledBrushCapsules(points, brush, config, &coatEnds);
  if (capsules.empty()) return {};

  std::vector<OutlineLayer> layers;
  if (HasCleanEdge(brush)) {
    ColorRgba color = MiddleColor(capsules.front());
    OutlineLayer layer;
    layer.opacity = static_cast<float>(color.a) / 255.0f;
    color.a = 255;
    layer.parts.push_back(
        {BuildBrushOutline(points, brush, config, capType, isClosedShape), color});
    layers.push_back(std::move(layer));
    return layers;
  }

  const double toleranceMm = config ? config->vectorExport.toleranceMm : kDefaultOutlineToleranceMm;
  size_t first = 0;
  for (size_t i = 0; i < coatEnds.size(); ++i) {
    const auto coat = std::span(capsules).subspan(first, coatEnds[i] - first);
    first = coatEnds[i];
    if (i < brush.coats.size() && brush.coats[i].paintMethod == PaintMethod::Lead) {
      AddLeadLayers(coat, brush.coats[i].lead, brush.grain, brush.widthMm, toleranceMm, layers);
      continue;
    }
    const CoatBlendMode blend =
        i < brush.coats.size() ? brush.coats[i].blendMode : CoatBlendMode::Normal;
    AddCoatLayers(coat, blend, brush.grain, toleranceMm, layers);
  }
  return layers;
}

// Shape recognition with this engine's settings, or with settings you pass in
ShapeRecognitionResult InkEngine::RecognizeShape(const std::vector<StrokePoint>& points) const {
  return RecognizeShape(points, m_config);
}

ShapeRecognitionResult InkEngine::RecognizeShape(const std::vector<StrokePoint>& points,
                                                 const InkingConfig& config) {
  return ShapeRecognizer::ClassifyAndFit(points, config);
}

}  // namespace Folio
