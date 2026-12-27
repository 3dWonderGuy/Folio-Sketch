// The start of the outline code: decides what kind of outline a stroke needs.

#include "pipelines/vector/ink_generator.hpp"

#include <vector>

namespace Folio {

InkPath InkGenerator::GenerateStroke(const std::vector<StrokePoint>& centerline, CapType capType,
                                     StrokePattern pattern, bool isStandardShape,
                                     double toleranceMm) {
  if (centerline.empty()) return {};

  // A ring needs three corners or more; anything less is drawn as an open stroke
  const bool isRing = isStandardShape && centerline.size() >= 3;
  // A ring has no ends, and its corners are always round
  if (isRing) capType = CapType::Round;

  if (pattern == StrokePattern::Solid || centerline.size() == 1) {
    return BuildSolidRibbon(centerline, capType, isRing, toleranceMm);
  }

  // Dashes and dots walk along the line, so a ring must end where it began
  std::vector<StrokePoint> line = centerline;
  if (isRing && (line.back().x != line.front().x || line.back().y != line.front().y)) {
    line.push_back(line.front());
  }
  return ApplyDiscontinuousPattern(line, pattern, toleranceMm);
}

}  // namespace Folio
