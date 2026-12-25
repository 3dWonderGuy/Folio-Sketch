#pragma once
// Turns a stroke's centerline into its outline: the shape you would get by tracing around the ink.
// Used for SVG and PDF export and wherever a 2D library fills shapes. Drawing on screen uses
// capsules instead (pipelines/capsule/).
//
// How an outline is made:
// 1. GenerateStroke decides between a closed shape and an open stroke.
// 2. Points that add nothing are dropped and sudden width changes softened (ink_stroke_filter).
// 3. Two edges are laid along the centerline, one on each side at the stroke's radius. Corners get
//    special care (ink_ribbon_corner).
// 4. Places where an edge crosses itself are cut out (ink_geometry_utils).
// 5. The edges are joined into one loop, with a cap at each end.
//
// Dashes and dots cut the centerline into pieces first and do the same for each piece.
//
// The code is spread over ink_generator_polygon.cpp (step 1 and closed shapes), _stroke.cpp (open
// strokes), _ribbon.cpp (steps 2 to 5), _caps.cpp (pen tips and ends) and _patterns.cpp (dashes and
// dots).

#include <vector>

#include "pipelines/vector/ink_path.hpp"
#include "core/ink_stroke_data.hpp"

namespace Folio {

// The shape of the pen tip, which also shapes the ends of a stroke
enum class CapType : uint8_t {
    Round = 0, // A circle, like a ballpoint
    Chisel,    // A thin slanted blade, for calligraphy
    Square     // A tall narrow block, like a highlighter
};

// Makes outlines. It keeps no state, so every function is static.
class InkGenerator {
public:
    // The outline of an unbroken line. With isClosedPolygon the last point joins the first and
    // there are no ends.
    static InkPath BuildSolidRibbon(const std::vector<StrokePoint>& pts,
                                    CapType capType = CapType::Round,
                                    bool isClosedPolygon = false);

    // The outline of any stroke; start here. isStandardShape is for closed shapes such as
    // rectangles: the line is joined into a ring, and the corners are always round whatever capType
    // says.
    static InkPath GenerateStroke(const std::vector<StrokePoint>& centerline,
                                  CapType capType = CapType::Round,
                                  StrokePattern pattern = StrokePattern::Solid,
                                  bool isStandardShape = false);

    // The outline of a single tap: the shape of the pen tip itself
    static InkPath TraceCap(const StrokePoint& pt,
                            CapType capType = CapType::Round);

    // Draws the end of a stroke, from one edge to the other, onto an outline being built. isTail is
    // true at the end of the stroke and false at its start. (dirX, dirY) points away from the
    // stroke, so the cap bulges outwards; leave it 0 to work it out from the edges.
    static void TraceCap(InkPath& path,
                         const StrokePoint& center,
                         const Point2D& leftPt,
                         const Point2D& rightPt,
                         CapType capType = CapType::Round,
                         bool isTail = true,
                         double dirX = 0.0,
                         double dirY = 0.0);

private:
    // An open stroke, with two ends
    static InkPath BuildStroke(const std::vector<StrokePoint>& centerline,
                               CapType capType = CapType::Round,
                               StrokePattern pattern = StrokePattern::Solid);

    // A closed shape. Joins the last point to the first when they are not the same already.
    static InkPath BuildPolygon(const std::vector<StrokePoint>& centerline,
                                StrokePattern pattern = StrokePattern::Solid);

    // Chooses one of the three functions below
    static InkPath ApplyDiscontinuousPattern(const std::vector<StrokePoint>& pts,
                                             StrokePattern pattern);

    // Dots, farther apart on thicker lines
    static InkPath BuildDottedPattern(const std::vector<StrokePoint>& pts);

    // Dashes of even length, measured along the line
    static InkPath BuildDashedPattern(const std::vector<StrokePoint>& pts);

    // Dash, gap, dot, gap, and so on
    static InkPath BuildDashDotPattern(const std::vector<StrokePoint>& pts);
};

} // namespace Folio
