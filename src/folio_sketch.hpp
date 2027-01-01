// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 3dWonderGuy (https://github.com/3dWonderGuy)
// Additional attribution term and commercial licensing: see NOTICE.

// Folio-Sketch: turns pen movement into ink. This is the one file an app includes.
//
//   Folio::Pen pen;
//   Folio::Brush brush = Folio::GetBrush(Folio::BrushPreset::FountainPen);
//
//   pen.Down(sample, brush);                      // The pen touches the page
//   pen.Move(sample);                             // Every time it moves
//   Folio::Ink live = pen.Frame(now);             // Every screen refresh: the stroke so far
//   Folio::Stroke stroke = pen.Up();              // It lifts. Keep the stroke.
//
//   Folio::Ink whole = Folio::Draw(stroke);       // The finished stroke, for the screen
//   auto layers = Folio::DrawVector(stroke);      // The finished stroke, for SVG or PDF
//
// The library only works out what to draw. Putting it on the screen or in a file is up to the app,
// with any graphics library. folio_backends/ has ready-made renderers, but nothing here needs them.
//
// What you pass in and get back:
//
//   StylusInputPoint  one report from the pen: place, pressure, tilt and time
//   Brush             how a stroke looks: width, color, effects    (engine/brush/brush.hpp)
//   InkingConfig      how the pen feels: smoothing, pressure, ...  (core/ink_config.hpp)
//   Stroke            a finished stroke, for the app to store
//   Ink               what to draw: a list of capsules (pipelines/capsule/ink_capsule.hpp)
//   OutlineLayer      the same as filled outlines, in color        (engine/ink_engine.hpp)
//
// Places and sizes are in millimeters on the page, whatever the zoom. Times are in seconds, on any
// clock, as long as the pen samples and `nowSec` use the same one.
//
// What stays the same: from version 1.0.0 on, code that uses the functions in this file, and the
// types they take and return, keeps working until 2.0.0. New things may be added. Everything else
// in src/, InkEngine included, can change in any version, also where this file includes it.

#ifndef FOLIO_SKETCH_HPP_
#define FOLIO_SKETCH_HPP_

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/ink_config.hpp"
#include "core/ink_stroke_data.hpp"
#include "core/shape_geometry.hpp"
#include "engine/brush/brush.hpp"
#include "engine/ink_engine.hpp"
#include "pipelines/capsule/ink_capsule.hpp"
#include "pipelines/fill/ink_fill.hpp"
#include "pipelines/fill/region_fill.hpp"
#include "pipelines/vector/ink_path.hpp"

namespace Folio {

// -------------------------------------------------------------------------------------------------
// Ink and strokes
// -------------------------------------------------------------------------------------------------

// What to draw, for a stroke in progress and a finished one alike.
struct Ink {
  // Short lines with round ends. Draw them in this order: later ones lie on top.
  std::vector<CapsuleInstance> capsules;
  // Where each coat of the brush ends in `capsules`, for renderers that blend coats differently.
  // Empty for a plain line.
  std::vector<uint32_t> coatEnds;
};

// A finished stroke. This is all an app has to store; everything else is made from it.
struct Stroke {
  Brush brush;                      // What it was drawn with
  std::vector<StrokePoint> points;  // The line, from start to end
  // The shape it was snapped to, so that it can be resized or filled later. Its kind is None for
  // ordinary ink.
  ShapeDefinition shape;
  // The line before the clean-up at pen up. Empty unless InkingConfig::postProcessing.keepRawPoints
  // is on.
  std::vector<StrokePoint> rawPoints;
  // When the pen lifted. Some brushes go on moving for a moment after that.
  double endTimeSec = 0.0;
};

// -------------------------------------------------------------------------------------------------
// Drawing with the pen
// -------------------------------------------------------------------------------------------------

// Draws one stroke at a time. For two pens at once, use two Pens. Not thread safe: use each Pen
// from one thread only.
class Pen {
 private:
  std::unique_ptr<InkEngine> m_engine;
  Ink m_ink;                    // Handed out by Frame; kept so that memory is reused
  float m_holdProgress = 0.0f;  // As of the last Frame
  double m_latestSec = 0.0;     // The latest time seen in this stroke

 public:
  Pen();
  ~Pen();

  // Can be moved, but not copied. A Pen that was moved from can only be destroyed or assigned to.
  Pen(Pen&&) noexcept;
  Pen& operator=(Pen&&) noexcept;

  // How the pen feels. To change something, copy GetSettings(), edit the copy and set it. Do that
  // between strokes: a stroke in progress is cancelled.
  [[nodiscard]] const InkingConfig& GetSettings() const;
  void SetSettings(const InkingConfig& settings);

  // The pen touches the page. The brush is copied. `zoom` is how far the view is zoomed in: 2 means
  // everything looks twice as large.
  void Down(const StylusInputPoint& sample, const Brush& brush, float zoom = 1.0f);

  // The pen moves. Pass every sample, one at a time or several at once in order.
  void Move(const StylusInputPoint& sample);
  void Move(std::span<const StylusInputPoint> samples);

  // What to draw now. Call it on every screen refresh while the pen is down, even if the pen did
  // not move: holding still can snap the stroke to a shape, and some brushes move by themselves.
  // The result includes a short guess of where the pen goes next, which hides the delay of the
  // screen. It is valid until the next call to this Pen, and empty if the pen is up.
  const Ink& Frame(double nowSec);

  // How long the pen has been held still, from 0 to 1. At 1 the stroke snaps to a shape, if it
  // looks like one. For drawing a progress ring. As of the last Frame.
  [[nodiscard]] float GetHoldProgress() const noexcept { return m_holdProgress; }

  // Gives your app the last word on a shape that the stroke snapped to: to line it up with a grid
  // or with other things on the page, to resize it from a corner instead of its center, or to
  // change it in a way of your own. Called when it snaps and whenever the pen reshapes it. Stays
  // for all later strokes; pass {} for none.
  //
  //   pen.SetShapeAdjuster([](const Folio::ShapeDrag& drag, Folio::ShapeDefinition& shape) {
  //     shape.center = SnapToMyGrid(shape.center);
  //   });
  void SetShapeAdjuster(ShapeAdjuster adjuster);

  // The pen lifts. Returns the finished stroke; it has no points if the pen was not down.
  Stroke Up();

  // Throws the stroke in progress away, for example when a palm touches the screen.
  void Cancel();

  [[nodiscard]] bool IsDown() const;

  // For advanced use: the engine this Pen runs on, with everything this file leaves out (see
  // engine/ink_engine.hpp). It belongs to the Pen and lives as long as the Pen does. InkEngine is
  // not part of the promise at the top of this file: it can change in any version.
  [[nodiscard]] InkEngine& GetEngine() noexcept { return *m_engine; }
};

// -------------------------------------------------------------------------------------------------
// Finished strokes
//
// `settings` matters for brushes that react to tilt, for curve smoothing, and for how fine
// DrawVector is, here and for the eraser. Pass the Pen's if you changed any of these.
// -------------------------------------------------------------------------------------------------

// The stroke at rest: nothing drips, blinks or wobbles any more.
[[nodiscard]] Ink Draw(const Stroke& stroke, const InkingConfig& settings = {});

// How large a stroke will be shown. Zoomed out, most of its detail is too small to see, and leaving
// that out makes pages with many strokes much faster.
struct DrawDetail {
  double pxPerMm = 0.0;     // Screen pixels to a mm on the page, zoom included. 0: every detail
  double maxErrorPx = 0.2;  // How far the line may be off. Above 0.2, curves get corners
};

// The stroke at rest, with only the detail that can be seen at this size. Draw it again when the
// zoom changes. From 100 % zoom on, ask for every detail, or the stroke changes a little when the
// pen lifts. Only plain, solid lines get simpler. Dashes, and brushes with a texture or a nib,
// depend on every point and are always drawn in full.
[[nodiscard]] Ink Draw(const Stroke& stroke, const DrawDetail& detail,
                       const InkingConfig& settings = {});

// The stroke as it looks at this moment. Use it while IsMoving is true.
[[nodiscard]] Ink Draw(const Stroke& stroke, double nowSec, const InkingConfig& settings = {});

// The stroke at rest as filled outlines, for SVG, PDF or printing: sharp at any size. Layers go
// bottom first. Fill the paths with the non-zero rule; InkPath::toSvgPath gives the text for SVG.
// Apply Brush::opacity to all layers together. Paper grain becomes an even, lighter tone.
[[nodiscard]] std::vector<OutlineLayer> DrawVector(const Stroke& stroke,
                                                   const InkingConfig& settings = {});

// True while the stroke still changes by itself, so it has to be drawn again on every refresh.
[[nodiscard]] bool IsMoving(const Stroke& stroke, double nowSec);

// The box around everything the stroke draws at rest, for selecting it and for redrawing only part
// of the page.
[[nodiscard]] BoundingBox2D GetBounds(const Stroke& stroke, const InkingConfig& settings = {});

// -------------------------------------------------------------------------------------------------
// Eraser
//
// The eraser is a circle that moves from one place to the next; for a tap, both are the same. Which
// strokes to test is up to the app: keep each stroke's GetBounds, and skip those far away.
// -------------------------------------------------------------------------------------------------

// True if the eraser touches the ink, as wide as the brush draws it. Also tells which stroke was
// tapped, to select it.
[[nodiscard]] bool Touches(const Stroke& stroke, Point2D from, Point2D to, double radiusMm,
                           const InkingConfig& settings = {});

// Cuts the eraser's path out and returns what is left: the same stroke if it was not touched, two
// or more if it was split, none if everything is gone. The pieces keep their brush, pressure, tilt
// and time, but a shape that was cut is no longer a shape.
[[nodiscard]] std::vector<Stroke> Erase(const Stroke& stroke, Point2D from, Point2D to,
                                        double radiusMm, const InkingConfig& settings = {});

// -------------------------------------------------------------------------------------------------
// Shapes
//
// A shape is a ShapeDefinition: its kind, place, size and angle (see core/shape_geometry.hpp). To
// move or resize one, change those numbers and make the stroke again.
// -------------------------------------------------------------------------------------------------

// The outline of a shape as a stroke, for shapes picked from a menu.
[[nodiscard]] Stroke MakeStroke(const ShapeDefinition& shape, const Brush& brush);

// Any line your app works out by itself, such as a sine wave or a graph: the points in order, close
// enough together to look round. The app decides how it is drawn, with anchors or in several steps,
// and calls this again whenever the line changes. To close it, end with the first point.
[[nodiscard]] Stroke MakeStroke(std::span<const Point2D> line, const Brush& brush);

// A vector drawing as ink, for example an SVG icon read with InkPath::fromSvgPath. Scale it to mm
// first. Curves stay within toleranceMm.
//
// For a drawing made of lines: one stroke for each separate line, as wide as the brush. A closed
// line ends at its first point.
[[nodiscard]] std::vector<Stroke> MakeStrokes(const InkPath& centerline, const Brush& brush,
                                              double toleranceMm = 0.05);
// For a drawing made of filled areas: one shape for each separate area, with its holes, to use with
// Fill. Follows the non-zero rule, like SVG does. The outlines may not cross each other.
[[nodiscard]] std::vector<ShapeDefinition> MakeShapes(const InkPath& outline,
                                                      double toleranceMm = 0.05);

// The shape a finished stroke looks like. Its kind is None if it does not look like one. While
// writing you do not need this: holding the pen still does it.
[[nodiscard]] ShapeDefinition FindShape(const Stroke& stroke, const InkingConfig& settings = {});

// -------------------------------------------------------------------------------------------------
// Fill
// -------------------------------------------------------------------------------------------------

// Color, a gradient, hatch lines or dots inside a shape: triangles and capsules to draw below its
// outline. Nothing for a line. Use about one screen pixel, in mm, for `softEdgeMm` if there is no
// outline to cover the edge.
[[nodiscard]] FillGeometry Fill(const ShapeDefinition& shape, const InfillStyle& style,
                                double softEdgeMm = 0.0);

// The paint bucket: the area around `point` that the strokes close off together. If its status is
// Ok, ShapeFromRegion turns it into a shape for Fill. Its `sources` are positions in `strokes`.
[[nodiscard]] FillRegion FindArea(std::span<const Stroke* const> strokes, Point2D point,
                                  const RegionFillSettings& settings = {});

// -------------------------------------------------------------------------------------------------
// Brushes
//
// Brush{} is a plain pen. You can also build your own: see engine/brush/brush.hpp.
// -------------------------------------------------------------------------------------------------

// A brush that comes with the library, or all of them, for a menu.
[[nodiscard]] Brush GetBrush(BrushPreset preset);
[[nodiscard]] std::vector<Brush> GetAllBrushes();

// A brush as text, to store with a document, and back again. LoadBrush returns nothing if the text
// is not a brush.
[[nodiscard]] std::string SaveBrush(const Brush& brush);
[[nodiscard]] std::optional<Brush> LoadBrush(std::string_view text);

}  // namespace Folio

#endif  // FOLIO_SKETCH_HPP_
