// The roughness of paper, as a picture that repeats: where a pencil touches the paper, and where
// it skips. The brush says how much of it shows (Brush::grain) and how fine it is
// (Brush::grainScale); drawing it is up to the app. The same pattern as in folio_backends, made
// there by the graphics chip.

#ifndef FOLIO_INSPECTOR_PAPER_HPP_
#define FOLIO_INSPECTOR_PAPER_HPP_

#include <cstdint>
#include <vector>

namespace Inspector {

constexpr int kPaperPixels = 780;     // Width and height of the picture
constexpr double kPaperCells = 40.0;  // Repeats after this many cells; a brush has
                                      // `grainScale` cells to the mm

// Four bytes a pixel: white, and as opaque as the pencil skips there
std::vector<uint8_t> MakePaper();

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_PAPER_HPP_
