#pragma once
// Turns a stroke's centerline into its outline: the shape you would get by tracing around the ink.
// Used for SVG and PDF export and wherever a 2D library fills shapes. Drawing on screen uses
// capsules instead (pipelines/capsule/).
//
// How an outline is made:
// 1. GenerateStroke decides between a closed shape and an open stroke, solid or broken
//    (ink_generator_stroke.cpp).
// 2. Points that cannot be seen are left out, such as a dot inside the next, bigger one.
// 3. Two edges are laid along the centerline, one on each side. On the outside of a bend the edge
//    follows the pen tip (ink_pen_tip).
// 4. The edges are joined into one loop, with the pen tip at both ends. Steps 2 to 4 are in
//    ink_generator_ribbon.cpp.
//
// Dashes and dots cut the centerline into pieces first and do the same for each piece
// (ink_generator_patterns.cpp).
//
// An outline goes over itself where the stroke does, so fill it with the non-zero rule. The
// even-odd rule would leave holes.

#include <vector>

#include "core/ink_stroke_data.hpp"
#include "pipelines/vector/ink_path.hpp"

namespace Folio {

// The shape of the pen tip, which also shapes the ends of a stroke
enum class CapType : uint8_t {
  Round = 0,  // A circle, like a ballpoint
  Chisel,     // A thin slanted blade, for calligraphy
  Square      // A tall narrow block, like a highlighter
};

// How far an outline may stray from the true edge of the ink, mm, unless the caller says otherwise.
// SVG text has two decimals, so finer than this would be lost there.
inline constexpr double kDefaultOutlineToleranceMm = 0.005;

// Makes outlines. It keeps no state, so every function is static.
class InkGenerator {
 public:
  // The outline of any stroke; start here. isStandardShape is for closed shapes such as
  // rectangles: the line is joined into a ring, and the corners are always round whatever capType
  // says. A larger toleranceMm gives fewer points and a smaller file.
  static InkPath GenerateStroke(const std::vector<StrokePoint>& centerline,
                                CapType capType = CapType::Round,
                                StrokePattern pattern = StrokePattern::Solid,
                                bool isStandardShape = false,
                                double toleranceMm = kDefaultOutlineToleranceMm);

  // The outline of an unbroken line. With isClosedPolygon the last point joins the first and
  // there are no ends.
  static InkPath BuildSolidRibbon(const std::vector<StrokePoint>& pts,
                                  CapType capType = CapType::Round, bool isClosedPolygon = false,
                                  double toleranceMm = kDefaultOutlineToleranceMm);

  // The outline of a single tap: the shape of the pen tip itself
  static InkPath TraceTap(const StrokePoint& pt, CapType capType = CapType::Round);

 private:
  // Chooses one of the three functions below. Each needs at least one point.
  static InkPath ApplyDiscontinuousPattern(const std::vector<StrokePoint>& pts,
                                           StrokePattern pattern, double toleranceMm);

  // Dots, farther apart on thicker lines
  static InkPath BuildDottedPattern(const std::vector<StrokePoint>& pts);

  // Dashes of even length, measured along the line
  static InkPath BuildDashedPattern(const std::vector<StrokePoint>& pts, double toleranceMm);

  // Dash, gap, dot, gap, and so on
  static InkPath BuildDashDotPattern(const std::vector<StrokePoint>& pts, double toleranceMm);
};

}  // namespace Folio
