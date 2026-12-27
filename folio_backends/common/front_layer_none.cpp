// For systems where there is no front layer yet

#include "folio_backends/common/front_layer.hpp"

namespace Folio::Backends {

bool FrontLayer::Init(void*, int, int) { return false; }
void FrontLayer::Shutdown() {}
bool FrontLayer::CanShow(const CapsuleBrush&, std::span<const BrushCoatSpec>) { return false; }
void FrontLayer::Draw(GlCapsuleRenderer&, std::span<const CapsuleInstance>,
                      std::span<const uint32_t>, const CanvasTransform&, const CapsuleBrush&,
                      std::span<const BrushCoatSpec>, const PixelBox&) {}
void FrontLayer::Finish() {}
void FrontLayer::HandOver() {}
void FrontLayer::Hide() {}

}  // namespace Folio::Backends
