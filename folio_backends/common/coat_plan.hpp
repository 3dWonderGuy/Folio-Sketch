// Splits a stroke into the parts that are drawn one after the other. All renderers use this, so
// that a brush looks the same with each of them.
//
// A coat is first drawn on an empty layer, where overlapping pieces do not add up, and then the
// layer goes onto the page as a whole. Drawn directly, a highlighter would show a dark dot wherever
// two of its capsules overlap. In solid ink the same happens to the soft edge: it gets thicker at
// every joint, and a thin line looks like a string of beads.
//
// Only a solid coat of several colors goes straight onto the page. On the layer the brighter color
// would win where two overlap, instead of the later one.
//
// A pencil is the opposite of all this: its touches are meant to add up. It goes straight onto the
// page too, unless there is a limit to how dark it gets: then the layer is what holds that limit.

#ifndef FOLIO_BACKENDS_COMMON_COAT_PLAN_HPP_
#define FOLIO_BACKENDS_COMMON_COAT_PLAN_HPP_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <vector>

#include "folio_backends/common/gl_capsule_renderer.hpp"  // CapsuleBrush

namespace Folio::Backends {

// Some capsules in a row that are drawn in the same way
struct CoatDraw {
  size_t first = 0;
  size_t count = 0;
  CapsuleBrush brush;
  bool layered = false;  // Draw it on an empty layer first
};

[[nodiscard]] inline bool IsSeeThrough(const CapsuleBrush& brush) noexcept {
  constexpr float kSolid = 0.999f;  // From here on the difference cannot be seen
  return brush.unionOverlap || brush.opacity < kSolid;
}

[[nodiscard]] inline bool NeedsLayer(const CapsuleBrush& brush) noexcept {
  return IsSeeThrough(brush) || brush.blend != CoatBlendMode::Normal;
}

// Whether all of it has the same color. How see-through it is may differ: the guessed ink at the
// tip of a live stroke fades out, and on the layer the stronger of two pieces wins anyway.
[[nodiscard]] inline bool IsOneColor(std::span<const CapsuleInstance> capsules) noexcept {
  const auto alphaOf = [](uint32_t color) { return static_cast<int>(color >> 24); };
  if (capsules.empty()) return true;
  // The most solid one says the most about the color
  const uint32_t solid = std::max_element(capsules.begin(), capsules.end(),
                                          [&](const CapsuleInstance& a, const CapsuleInstance& b) {
                                            return alphaOf(a.colorRgba) < alphaOf(b.colorRgba);
                                          })
                             ->colorRgba;

  const auto isSame = [&](uint32_t color) {
    if (color == solid) return true;  // Nearly always
    // Red, green and blue were multiplied by alpha and rounded, so undo that and allow for it
    const int alpha = alphaOf(color), solidAlpha = alphaOf(solid);
    for (int shift = 0; shift < 24; shift += 8) {
      const int part = static_cast<int>(color >> shift & 0xFF);
      const int solidPart = static_cast<int>(solid >> shift & 0xFF);
      if (std::abs(part * solidAlpha - solidPart * alpha) > alpha + solidAlpha) return false;
    }
    return true;
  };
  return std::all_of(capsules.begin(), capsules.end(), [&](const CapsuleInstance& c) {
    return isSame(c.colorRgba) && isSame(c.colorRgbaEnd);
  });
}

// Replaces `out`. For coatEnds and coats see GlCapsuleRenderer::Render.
inline void PlanCoats(std::span<const CapsuleInstance> capsules, std::span<const uint32_t> coatEnds,
                      std::span<const BrushCoatSpec> coats, const CapsuleBrush& brush,
                      std::vector<CoatDraw>& out) {
  out.clear();
  if (capsules.empty()) return;
  const auto blendOf = [&](size_t coat) {
    return coat < coats.size() ? coats[coat].blendMode : CoatBlendMode::Normal;
  };

  // Without coats it is all one part. So it is if the stroke is see-through as a whole, unless a
  // coat mixes in its own way: that only works if it reaches the page by itself.
  const auto isLead = [&](size_t coat) {
    return coat < coats.size() && coats[coat].paintMethod == PaintMethod::Lead;
  };
  bool hasOwnMixing = false;
  for (size_t i = 0; i < coatEnds.size(); ++i) {
    hasOwnMixing |=
        blendOf(i) == CoatBlendMode::Multiply || blendOf(i) == CoatBlendMode::Add || isLead(i);
  }
  if (coatEnds.empty() || (!hasOwnMixing && IsSeeThrough(brush))) {
    out.push_back({0, capsules.size(), brush, NeedsLayer(brush) || IsOneColor(capsules)});
    return;
  }

  size_t first = 0;
  for (size_t i = 0; i < coatEnds.size(); ++i) {
    const size_t end = std::min<size_t>(coatEnds[i], capsules.size());
    if (end <= first) continue;  // An empty coat
    const auto part = capsules.subspan(first, end - first);

    CapsuleBrush coat = brush;
    coat.blend = blendOf(i);
    if (isLead(i)) {
      const PencilLead& lead = coats[i].lead;
      coat.addsUp = true;
      coat.unionOverlap = false;
      coat.softness = lead.GetSoftEdge();
      coat.opacity *= lead.GetDarkest();
      coat.grain = std::min(coat.grain * lead.GetHoles(), 1.0f);
      out.push_back({first, part.size(), coat, NeedsLayer(coat)});
      first = end;
      continue;
    }
    coat.unionOverlap |= coat.blend != CoatBlendMode::Normal;
    // Also if only some of its colors are see-through
    coat.unionOverlap |= std::any_of(part.begin(), part.end(), [](const CapsuleInstance& c) {
      return (c.colorRgba >> 24) < 255u;
    });
    out.push_back({first, part.size(), coat, NeedsLayer(coat) || IsOneColor(part)});
    first = end;
  }
}

}  // namespace Folio::Backends

#endif  // FOLIO_BACKENDS_COMMON_COAT_PLAN_HPP_
