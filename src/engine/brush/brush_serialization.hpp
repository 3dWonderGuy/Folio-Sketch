#pragma once
/**
 * @file src/engine/brush/brush_serialization.hpp
 * @brief A brush as text, to store with a document or share, and back again.
 *
 * Applications reach these through InkEngine::SaveBrush and InkEngine::LoadBrush.
 */

#include <optional>
#include <string>
#include <string_view>

#include "engine/brush/brush.hpp"

namespace Folio {

// Everything in the brush, one "key=value" per line.
[[nodiscard]] std::string SerializeBrush(const Brush& brush);

// Reads that text. Names it doesn't know are skipped and missing ones keep their default, so older
// files still load after settings are added. Returns nothing if the text is not a brush, or is from
// a newer version of the format.
[[nodiscard]] std::optional<Brush> ParseBrush(std::string_view text);

}  // namespace Folio
