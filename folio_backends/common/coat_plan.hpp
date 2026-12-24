#pragma once
/**
 * =========================================================================================
 * @file folio_backends/common/coat_plan.hpp
 * @brief How a brush stroke splits into draws, shared by the OpenGL and SDL_GPU renderers.
 * =========================================================================================
 */

#include <algorithm>
#include <span>
#include <vector>
#include "folio_backends/common/gl_capsule_renderer.hpp" // CapsuleBrush

namespace Folio::Backends {

struct CoatDraw {
    size_t first = 0;       ///< First capsule instance
    size_t count = 0;
    CapsuleBrush brush;
    bool layered = false;   ///< Draw alone with MAX into an empty layer, then put that on the page
};

/** A see-through or union draw must not darken where its own segments overlap. */
[[nodiscard]] inline bool NeedsLayer(const CapsuleBrush& brush, bool singlePassWet) noexcept {
    return !(brush.blend == CoatBlendMode::Normal &&
             (singlePassWet || (!brush.unionOverlap && brush.opacity >= 0.999f)));
}

/**
 * @param coatEnds One past the last instance of each coat, from BuildBrushCapsules; may be empty.
 * @param coats    The recipe's coats, for their blend modes; may be empty.
 */
inline void PlanCoats(std::span<const CapsuleInstance> instances, std::span<const uint32_t> coatEnds,
                      std::span<const BrushCoatSpec> coats, const CapsuleBrush& brush, bool singlePassWet,
                      std::vector<CoatDraw>& out) {
    out.clear();
    if (instances.empty()) return;
    const auto blendOf = [&](size_t coat) {
        return coat < coats.size() ? coats[coat].blendMode : CoatBlendMode::Normal;
    };
    bool mixed = false; // any coat that needs its own way of mixing with the page
    for (size_t i = 0; i < coatEnds.size(); ++i) {
        mixed |= blendOf(i) == CoatBlendMode::Multiply || blendOf(i) == CoatBlendMode::Add;
    }
    // A translucent or union brush already draws the whole stroke as one layer
    if (coatEnds.empty() || (!mixed && (brush.unionOverlap || brush.opacity < 0.999f))) {
        out.push_back({ 0, instances.size(), brush, NeedsLayer(brush, singlePassWet) });
        return;
    }
    size_t first = 0;
    for (size_t index = 0; index < coatEnds.size(); ++index) {
        const size_t end = std::min<size_t>(coatEnds[index], instances.size());
        if (end <= first) continue;
        CapsuleBrush coat = brush;
        coat.blend = blendOf(index);
        coat.unionOverlap |= coat.blend != CoatBlendMode::Normal;
        for (size_t i = first; i < end && !coat.unionOverlap; ++i) {
            coat.unionOverlap = (instances[i].colorRgba >> 24) < 255u;
        }
        out.push_back({ first, end - first, coat,
                        NeedsLayer(coat, !coat.unionOverlap && coat.opacity >= 0.999f) });
        first = end;
    }
}

} // namespace Folio::Backends
