// The parts of InkEngine that need no stroke in progress: brushes, drawing data for stored
// strokes, and shape recognition. See ink_engine.cpp for the other files.

#include "engine/ink_engine.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <ink_stroke_modeler/stroke_modeler.h>

#include "engine/brush/brush_presets.hpp"
#include "engine/brush/brush_serialization.hpp"
#include "engine/physics/ink_stroke_finisher.hpp"
#include "engine/post_processing/shape_recognizer.hpp"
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

// A dashed or dotted line
bool IsBroken(const Brush& brush) {
  return brush.pattern != StrokePattern::Solid && brush.pattern != StrokePattern::Custom;
}

// True if the outline is simply the edge of the line, which is smaller and smoother than the
// outline of every piece of ink
bool HasCleanEdge(const Brush& brush) {
  return IsBroken(brush) || (InkEngine::IsPlainPen(brush) && !brush.emitsSnow);
}

bool IsInvisible(const CapsuleInstance& c) {
  return (c.colorRgba >> 24) == 0 && (c.colorRgbaEnd >> 24) == 0;
}

// Adds the outline of the capsules to the path. Capsules that follow each other, each starting
// where the last one ended, become one smooth line. All outlines turn the same way, so where they
// overlap they join instead of cancelling out.
void AddOutline(InkPath& path, std::span<const CapsuleInstance> capsules, double toleranceMm) {
  const auto continues = [](const CapsuleInstance& a, const CapsuleInstance& b) {
    return a.pointB.x == b.pointA.x && a.pointB.y == b.pointA.y && a.radii.y == b.radii.x;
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

// Adds one coat, which may change color and opacity along the way, as layers of plain colors.
//
// On screen a see-through coat does not get darker where it overlaps itself. A layer keeps that,
// because its opacity applies to the layer as a whole. Where the opacity changes along the stroke
// (a pencil pressed harder), the coat becomes a few layers on top of each other: the first has all
// of it, the next only what is darker than that, and so on.
void AddCoatLayers(std::span<const CapsuleInstance> capsules, CoatBlendMode blend,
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
    const float wanted = (static_cast<float>(lightest) + static_cast<float>(range) *
                                                             (static_cast<float>(step) + 0.5f) /
                                                             static_cast<float>(steps)) /
                         255.0f;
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
    const StrokePattern pattern = IsBroken(brush) ? brush.pattern : StrokePattern::Solid;
    return InkGenerator::GenerateStroke({points.begin(), points.end()}, capType, pattern,
                                        isClosedShape, toleranceMm);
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
    const CoatBlendMode blend =
        i < brush.coats.size() ? brush.coats[i].blendMode : CoatBlendMode::Normal;
    AddCoatLayers(std::span(capsules).subspan(first, coatEnds[i] - first), blend, toleranceMm,
                  layers);
    first = coatEnds[i];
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
