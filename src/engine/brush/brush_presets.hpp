#pragma once
/**
 * @file src/engine/brush/brush_presets.hpp
 * @brief The brushes that come with the library.
 *
 * Applications reach them through InkEngine::GetBuiltInBrushPresets and GetBrushPreset.
 */

#include <vector>

#include "engine/brush/brush.hpp"

namespace Folio {

// All of them, each with a name and a description. The first is the plain solid line.
[[nodiscard]] std::vector<Brush> BuiltInBrushes();

// One of them.
[[nodiscard]] Brush BuiltInBrush(BrushPreset preset);

}  // namespace Folio
