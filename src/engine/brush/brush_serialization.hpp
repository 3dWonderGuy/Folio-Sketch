#pragma once
/**
 * =========================================================================================
 * @file src/engine/brush/brush_serialization.hpp
 * @brief A brush definition as text, so applications can store it and read it back.
 * =========================================================================================
 */

#include <optional>
#include <string>
#include <string_view>
#include "engine/brush/brush_recipe.hpp"

namespace Folio {

/**
 * @brief Every field of the recipe, coats and modulators included, as "key=value" lines.
 */
[[nodiscard]] std::string SerializeBrush(const BrushRecipe& recipe);

/**
 * @brief Reads SerializeBrush text. Unknown keys are skipped and missing ones keep their
 *        defaults, so old saves survive new fields. Returns nothing for text that is not a
 *        brush, or was written by a newer format version.
 */
[[nodiscard]] std::optional<BrushRecipe> ParseBrush(std::string_view text);

} // namespace Folio
