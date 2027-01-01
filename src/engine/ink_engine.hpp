// The front door of the library: turns pen samples into ink.
//
// One stroke goes through the engine like this:
//   1. BeginStroke     the pen touches down
//   2. AppendPoint     the pen moves, once for every sample (IngestSamples takes many at once)
//   3. LiveCapsuleSpan, PredictedCapsuleSpan
//                      the host asks, once a frame, for what to draw
//   4. FinishStroke    the pen lifts; the finished stroke is handed back to be stored
//      or CancelStroke to throw it away
//
// Positions are in world millimeters, times in seconds, angles in radians.
//
// One engine handles one stroke at a time and is not thread safe: even the const getters rebuild
// cached data. The static functions need no engine.

#ifndef FOLIO_ENGINE_INK_ENGINE_HPP_
#define FOLIO_ENGINE_INK_ENGINE_HPP_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/ink_config.hpp"
#include "core/ink_stroke_data.hpp"
#include "core/shape_types.hpp"
#include "engine/brush/brush.hpp"
#include "pipelines/capsule/ink_capsule.hpp"
#include "pipelines/raster/ink_raster.hpp"
#include "pipelines/vector/ink_generator.hpp"
#include "pipelines/vector/ink_path.hpp"

namespace ink::stroke_model {
struct Result;
}

namespace Folio {

class InkPhysicsBridge;

// A stroke after the pen lifted: everything a host needs to store it. It holds no drawing data or
// hit-testing data; capsules, outlines, dabs and segments are built from modeledPoints when needed.
struct FinishedStrokeData {
  Brush brush;  // What it was drawn with
  // The shape this stroke is, if it is one: kind, size and position, so it can be resized and
  // filled later. It does not matter whether it was recognized or chosen. kind is None for
  // freehand ink.
  ShapeDefinition shape;
  // The centerline before the pen-up clean-up. Empty unless postProcessing.keepRawPoints is on.
  std::vector<StrokePoint> rawModeledPoints;
  std::vector<StrokePoint> modeledPoints;  // The final centerline
};

// What the app can go by when it adjusts a snapped shape (see InkEngine::SetShapeAdjuster)
struct ShapeDrag {
  ShapeDefinition start;  // As it snapped, before the pen reshaped it
  Point2D penStart;       // Where the pen was then, world mm
  Point2D pen;            // Where it is now. The same as penStart until the pen moves on.
};

// Changes `shape` in any way the app likes. It arrives the way the library would draw it: resized
// and turned around its center, or for a line, with its end at the pen.
using ShapeAdjuster = std::function<void(const ShapeDrag& drag, ShapeDefinition& shape)>;

// One area of plain color in the outline of a brush stroke. Fill it with the non-zero rule.
struct OutlinePart {
  InkPath path;
  ColorRgba color;  // Always solid; the opacity is in the layer
};

// Parts that are drawn together, later ones on top. The opacity and the blend mode apply to the
// layer as a whole, so parts that overlap do not get darker.
struct OutlineLayer {
  float opacity = 1.0f;
  CoatBlendMode blend = CoatBlendMode::Normal;
  std::vector<OutlinePart> parts;
};

// See the top of this file for how a stroke goes through it.
class InkEngine {
 private:
  // -------------------------------------------------------------------------------------------
  // The stroke being drawn
  // -------------------------------------------------------------------------------------------
  bool m_isStrokeActive = false;
  Brush m_activeBrush;
  float m_zoomScale = 1.0f;
  std::vector<StylusInputPoint> m_activeStrokePoints;  // The pen samples as they arrived
  std::vector<StrokePoint> m_liveModeledPoints;        // The smoothed centerline made from them

  // -------------------------------------------------------------------------------------------
  // Settings
  // -------------------------------------------------------------------------------------------
  InkingConfig m_config;  // As the host set them
  // The settings used for this stroke: m_config combined with the brush's on/off switches. For
  // example, speed thinning is off here if the brush does not want it, even if m_config does.
  InkingConfig m_evalConfig;

  // -------------------------------------------------------------------------------------------
  // Smoothing and width
  // -------------------------------------------------------------------------------------------
  std::unique_ptr<InkPhysicsBridge> m_physicsBridge;              // Google's ink stroke modeler
  std::vector<ink::stroke_model::Result> m_physicsResultsBuffer;  // Reused for every sample
  float m_modeledSpeedMmPerSec = 0.0f;
  float m_speedWidthFactor = 1.0f;  // From speed thinning, 1 = full width
  float m_fullRadiusMm = 0.0f;      // Of the newest point, before the thin start

  // The thin start, see UpdateThinStart
  bool m_isStarting = false;              // Its points may still change
  float m_dotShare = 0.0f;                // 1 once the pen rested and its mark became a full dot
  float m_landingSpeed = 0.0f;            // Of the pen as it touched down, on-screen mm/s
  std::vector<float> m_startFullRadiiMm;  // Of the points in the thin part, before it was thinned
  double m_lastModeledTimeSec = 0.0;
  double m_lastPointTimeSec = 0.0;  // Time of the newest pen sample
  float m_lastHeadingRad = 0.0f;    // Direction the line was last going
  // False until the line has moved: before that it has no direction, so it can't have turned
  bool m_hasHeading = false;
  float m_currentTurnAngleRad = 0.0f;  // How much it last turned; sharp turns drop the prediction

  // A resting pen, see ToModelSample (used in case where pen stops and we prevent the modeler from
  // tripping). The modeler pulls the ink after the pen like a spring, so during a pause the ink
  // catches up and then draws a hook when the pen moves on. To prevent that, the modeler's clock
  // stops after physics.restTimeLimitMs of rest. This is separate from hold to snap.
  double m_modelTimeSec = 0.0;  // The clock the modeler runs on
  double m_fedTimeSec = 0.0;    // Real time of the last sample the modeler got
  double m_restUsedSec = 0.0;   // Rest time the modeler has seen in the current pause
  double m_restX = 0.0;
  double m_restY = 0.0;

  // -------------------------------------------------------------------------------------------
  // Drawing data, built only when asked for
  //
  // The pen reports about 240 times a second, but the screen redraws only 60 to 120 times. So a new
  // pen sample does not build anything to draw. It only marks the data below as out of date
  // ("dirty"), and the getters build it when the host asks. A capsule is one short, round-ended
  // piece of line that the graphics card draws.
  //
  // These are mutable so that the const getters can build them: asking what to draw changes
  // nothing the host can see.
  // -------------------------------------------------------------------------------------------

  // The ink drawn so far
  mutable std::vector<CapsuleInstance> m_liveCapsules;
  mutable bool m_capsulesDirty = false;  // New points arrived since these were built
  // Used by brushes with effects, which are rebuilt whole: where each coat ends, the points they
  // were built from (line and predicted tail), and the time they show
  mutable std::vector<uint32_t> m_liveCoatEnds;
  mutable std::vector<StrokePoint> m_brushPointsBuffer;
  mutable double m_liveBuildTimeSec = 0.0;
  // How many capsules at the start are finished, so that only the new end has to be built
  mutable size_t m_validLiveSegments = 0;

  // The prediction: a guess of where the line goes next, drawn ahead of the pen to hide lag
  mutable std::vector<StrokePoint> m_predictedPointsBuffer;  // The guessed points
  mutable bool m_predictionDirty = false;                    // The guess is out of date
  mutable std::vector<CapsuleInstance> m_predictedCapsules;  // The guess as capsules
  mutable bool m_predictedCapsulesDirty = false;             // Those capsules are out of date
  // The modeler writes its raw guess here; kept so that memory is not allocated every time
  mutable std::vector<ink::stroke_model::Result> m_predictionResultsBuffer;

  // -------------------------------------------------------------------------------------------
  // Shape snapping
  // -------------------------------------------------------------------------------------------
  // Not settings (those are config.shapeSnapping) but what the engine remembers about this stroke.

  // Holding the pen still to snap: where it came to rest and since when
  double m_holdX = 0.0;
  double m_holdY = 0.0;
  double m_holdSinceSec = 0.0;
  bool m_holdSpent = false;  // Already tried here, so don't try again until the pen moves on

  // After a snap, while the pen is still down
  bool m_isSnapped = false;     // The freehand ink has been replaced
  ShapeDefinition m_snapShape;  // The shape now; kind is None when not snapped to one
  ShapeDefinition m_snapBase;   // The shape as first snapped. Every resize starts again from this,
                                // so that small errors don't pile up
  Point2D m_snapAnchor;         // Where the pen was at the snap
  Point2D m_snapPen;            // Where it is now
  Point2D m_snapOffset;         // How far MoveSnappedShape has moved it, all calls together
  ShapeAdjuster m_adjustShape;  // The app's say in it. May be empty.
  // The pen wobbles after a snap, mostly as it lifts. This stays false, and the shape unchanged,
  // until the pen moves clearly away from m_snapAnchor (more than movementThresholdMm on screen).
  // From then on the pen resizes and rotates the shape.
  bool m_snapAdjusting = false;
  float m_snapRadius = 0.0f;  // Half the line width of the outline, taken from the freehand stroke
  std::vector<StrokePoint> m_freehandPoints;  // The stroke as drawn, kept with the finished stroke

  // The pen sample as the modeler should see it: on a clock that stops while the pen rests, so a
  // pause does not draw a hook. Returns false if the modeler should not get it at all.
  bool ToModelSample(const StylusInputPoint& pt, StylusInputPoint& out);

  // Pen down and pen moves: restart the wait for a shape snap, and note that the guess is out of
  // date.
  void RestartHold(double worldX, double worldY, double timeSec) noexcept;
  void MarkPredictionDirty() noexcept;

  // Pen up: hands over a shape as it is, or tidies a freehand line.
  FinishedStrokeData FinishSnappedStroke();
  void CleanUpFinishedPoints(std::vector<StrokePoint>& points) const;

  // Adds the modeler's new points to the centerline, giving each its width.
  void ProcessPhysicsResults(const std::vector<ink::stroke_model::Result>& results);

  // The pen's speed and how sharply it turned, from the modeler's newest point.
  void UpdateSpeed(const ink::stroke_model::Result& res);
  void UpdateTurnAngle(const ink::stroke_model::Result& res);
  void SpreadZoomedWidth(StrokePoint& pt) const noexcept;
  void UpdateThinStart();
  void ThinStart(std::vector<StrokePoint>& points, float dotShare) const;
  void SharpenEnd(std::vector<StrokePoint>& points) const;

  // One modeler point as a stroke point, with tilt smoothed and width from pressure and tilt.
  StrokePoint ToStrokePoint(const ink::stroke_model::Result& res) const;

  // The line width in mm for this pressure, before tilt and speed.
  [[nodiscard]] float WidthForPressure(float pressure) const noexcept;

  // The pen moved after a snap
  void DragSnappedShape(double worldX, double worldY);
  // Works out the shape from m_snapBase, the pen and the offset, asks the app, and draws it.
  void ReshapeSnappedShape();
  void RebuildLiveCapsules() noexcept;

  // True if the line turns too sharply to guess where it goes next.
  [[nodiscard]] bool IsTurningSharply() const noexcept;
  // 0 to 1: how much of the predicted tail the bend of the line leaves.
  [[nodiscard]] float TailShareForTurn() const noexcept;

  // Bring the cached data above up to date: the ink, the guessed points, and the guess as capsules.
  void SyncLiveCapsules() const;
  void ComputePredictedPoints() const;
  void BuildPredictedCapsules() const;

  // Refreshes m_evalConfig after the settings or the brush change.
  void UpdateEvalConfig() noexcept;
  // Passes the smoothing settings on to the modeler.
  void UpdatePhysicsParams();

 public:
  InkEngine();
  ~InkEngine();

  // An engine holds a stroke in progress, so it can't be copied or moved.
  InkEngine(const InkEngine&) = delete;
  InkEngine& operator=(const InkEngine&) = delete;
  InkEngine(InkEngine&&) = delete;
  InkEngine& operator=(InkEngine&&) = delete;

  // -------------------------------------------------------------------------------------------
  // Settings
  // -------------------------------------------------------------------------------------------

  // To change settings, copy GetConfig(), edit the copy and pass it to SetConfig.
  [[nodiscard]] const InkingConfig& GetConfig() const noexcept { return m_config; }
  // Call between strokes. A stroke still in progress is cancelled.
  void SetConfig(const InkingConfig& config);

  // -------------------------------------------------------------------------------------------
  // Drawing a stroke
  // -------------------------------------------------------------------------------------------

  // The pen touches down. Drops any unfinished stroke.
  //   pressure   0 to 1, below 0 if the device has none
  //   timeSec    any clock that never goes backwards during a stroke
  //   brush      how the stroke looks; copied, so the caller may change it afterwards
  //   zoomScale  how far the view is zoomed in
  void BeginStroke(double worldX, double worldY, float pressure, double timeSec, const Brush& brush,
                   float zoomScale = 1.0f, float tiltX = 0.0f, float tiltY = 0.0f);
  // The same, from a pen sample.
  void BeginStroke(const StylusInputPoint& sample, const Brush& brush, float zoomScale = 1.0f) {
    BeginStroke(sample.x, sample.y, sample.pressure, sample.timestampSec, brush, zoomScale,
                sample.tiltX, sample.tiltY);
  }

  // The pen moves. Does nothing without a stroke. Once snapped, it reshapes the shape instead.
  void AppendPoint(double worldX, double worldY, float pressure, double timeSec, float tiltX = 0.0f,
                   float tiltY = 0.0f);

  // AppendPoint for a batch, in order, such as the history of an Android MotionEvent.
  void IngestSamples(std::span<const StylusInputPoint> samples) {
    for (const StylusInputPoint& s : samples) {
      AppendPoint(s.x, s.y, s.pressure, s.timestampSec, s.tiltX, s.tiltY);
    }
  }

  // The pen lifts. Cleans up the stroke and returns it. Empty if there is no stroke.
  FinishedStrokeData FinishStroke();

  // Throws the stroke away.
  void CancelStroke();

  // Removes the predicted tail until the next sample, for when the pen is about to lift.
  void HidePrediction() noexcept;

  // True if the brush only paints the line itself, so its outline is the edge of the line
  [[nodiscard]] static bool IsPlainPen(const Brush& brush) noexcept;
  // True if the live stroke has to be built by the brush code, not as a plain line
  [[nodiscard]] bool HasLiveEffects() const noexcept;

  // Removes the predicted tail if the pen has sent nothing for config.prediction.staleAfterMs.
  // nowSec is on the same clock as the pen samples. Call it every frame while the pen is down:
  // a pen that stops sends no events. True if a tail was removed, so the screen needs redrawing.
  bool DropStalePrediction(double nowSec) noexcept;

  // Lets the mark under a pen that touched down and stays there grow into a full dot. nowSec is on
  // the same clock as the pen samples. Call it every frame while the pen is down.
  void GrowRestingDot(double nowSec) noexcept;

  // True from BeginStroke until the stroke is finished or cancelled.
  [[nodiscard]] bool IsStrokeActive() const noexcept { return m_isStrokeActive; }
  [[nodiscard]] const Brush& GetActiveBrush() const noexcept { return m_activeBrush; }

  // -------------------------------------------------------------------------------------------
  // What to draw while the pen is down
  //
  // The references and spans stay valid until the next call that changes the stroke.
  // -------------------------------------------------------------------------------------------

  // The smoothed centerline so far.
  [[nodiscard]] const std::vector<StrokePoint>& GetLiveModeledPoints() const noexcept {
    return m_liveModeledPoints;
  }
  // Where the line is expected to go next. Empty if prediction is off.
  [[nodiscard]] const std::vector<StrokePoint>& GetPredictedPoints() const noexcept;

  // The same two as GPU capsules, drawn with the active brush, ready for a backend in
  // folio_backends/. Draw both, whatever the brush. A brush with effects puts its predicted tail
  // into LiveCapsuleSpan, so the effect runs on into it, and leaves PredictedCapsuleSpan empty.
  // nowSec, on the pen samples' clock, moves animated brushes; 0 means the newest sample's time.
  [[nodiscard]] std::span<const CapsuleInstance> LiveCapsuleSpan(
      double nowSec = 0.0) const noexcept;
  [[nodiscard]] std::span<const CapsuleInstance> PredictedCapsuleSpan() const noexcept;
  // Where each coat of the brush ends in LiveCapsuleSpan, for renderers that blend coats
  // differently. Empty for a plain line. Ask after LiveCapsuleSpan.
  [[nodiscard]] std::span<const uint32_t> LiveCoatEnds() const noexcept;

  // -------------------------------------------------------------------------------------------
  // Shape snapping, while the pen is still down
  //
  // Automatic: call UpdateHoldToSnap every frame. Manual: call SnapStroke when you choose, or
  // recognize GetLiveModeledPoints() yourself and pass the result to ReplaceStroke. A replaced
  // stroke no longer follows the pen and finishes as it is.
  // -------------------------------------------------------------------------------------------

  // Snaps once the pen has rested long enough (config.shapeSnapping). nowSec is on the same clock
  // as the pen samples. Returns how far the hold has got, 0 to 1.
  float UpdateHoldToSnap(double nowSec);

  // True while a resting pen could still snap, so the host has to keep calling UpdateHoldToSnap.
  [[nodiscard]] bool IsHoldPending() const noexcept {
    return m_isStrokeActive && m_config.shapeSnapping.enableHoldToSnap && !m_isSnapped &&
           !m_holdSpent;
  }

  // Recognizes the stroke and snaps it if it is a shape. The result's type is None if not.
  ShapeRecognitionResult SnapStroke();

  // Snaps to a shape you choose. Further pen movement resizes and rotates it around its center
  // (for a line, the end follows the pen).
  bool SnapToShape(const ShapeDefinition& shape);

  // Replaces the stroke with your own points. False without a stroke or with fewer than 2 points.
  bool ReplaceStroke(std::vector<StrokePoint> points);

  // Gives the app the last word on a snapped shape, to line it up with a grid or with other things
  // on the page, or to resize it from another point than its center. Called when a shape snaps and
  // whenever it is reshaped after that. Stays until it is replaced; pass {} for none.
  void SetShapeAdjuster(ShapeAdjuster adjuster) { m_adjustShape = std::move(adjuster); }

  // Moves the snapped shape, for example with a second finger.
  void MoveSnappedShape(double dxMm, double dyMm);

  // True once the freehand ink was replaced, by a shape or by your own points.
  [[nodiscard]] bool IsStrokeSnapped() const noexcept { return m_isSnapped; }
  // kind is None unless the stroke was snapped to a shape.
  [[nodiscard]] const ShapeDefinition& GetSnappedShape() const noexcept { return m_snapShape; }

  // -------------------------------------------------------------------------------------------
  // Recognizing shapes in any points
  // -------------------------------------------------------------------------------------------

  // With this engine's settings.
  [[nodiscard]] ShapeRecognitionResult RecognizeShape(const std::vector<StrokePoint>& points) const;
  // With settings you pass in; needs no engine.
  [[nodiscard]] static ShapeRecognitionResult RecognizeShape(const std::vector<StrokePoint>& points,
                                                             const InkingConfig& config);

  // -------------------------------------------------------------------------------------------
  // Brushes
  // -------------------------------------------------------------------------------------------

  // The brushes that come with the library: all of them, for a menu, or one.
  [[nodiscard]] static std::vector<Brush> GetBuiltInBrushPresets();
  [[nodiscard]] static Brush GetBrushPreset(BrushPreset preset);

  // A brush as text to store with a document, and back again. LoadBrush returns nothing if the
  // text can't be read.
  [[nodiscard]] static std::string SaveBrush(const Brush& brush);
  [[nodiscard]] static std::optional<Brush> LoadBrush(std::string_view text);

  // -------------------------------------------------------------------------------------------
  // Drawing data for stored strokes
  //
  // tiltConfig is for brush effects driven by tilt. It may be null, and then there is no tilt.
  // -------------------------------------------------------------------------------------------

  // A stroke as GPU capsules, drawn with its brush; Brush{} with a color and pattern gives a plain,
  // dashed or dotted line. currentTimeSec drives animation. strokeEndTimeSec is when the
  // pen lifted, or 0 if it has not. coatEnds, if given, receives where each coat ends.
  static void BuildBrushCapsules(std::span<const StrokePoint> points, const Brush& brush,
                                 double currentTimeSec, std::vector<CapsuleInstance>& outInstances,
                                 double strokeEndTimeSec = 0.0,
                                 std::vector<uint32_t>* coatEnds = nullptr,
                                 const InkingConfig* tiltConfig = nullptr);

  // Stamps for the raster (painting) brushes.
  static void BuildStrokeRasterDabs(std::span<const StrokePoint> points, ColorRgba baseColor,
                                    const RasterBrushConfig& config,
                                    std::vector<RasterDabInstance>& outDabs,
                                    const InkingConfig* tiltConfig = nullptr) {
    RasterDabBuilder::BuildDabInstances(points, baseColor, config, outDabs,
                                        SurfaceMaterial::SmoothPaper(), tiltConfig);
  }

  // The centerline as straight pieces, for erasing and selecting (see core/stroke_collision.hpp).
  [[nodiscard]] static std::vector<Segment1D> BuildHitTestSegments(
      const std::vector<StrokePoint>& points);

  // The box around everything a brush stroke draws, including parts that reach past the
  // centerline such as drips and lights. For selection, tapping and redraw areas.
  [[nodiscard]] static BoundingBox2D ComputeBrushBounds(std::span<const StrokePoint> points,
                                                        const Brush& brush,
                                                        const InkingConfig* tiltConfig = nullptr);

  // The outline of a stroke as one path, for the clipboard and hit testing; fill it with the
  // non-zero rule. A plain pen, or a dashed or dotted line, gives the clean edge of the line. Any
  // other brush gives a loop around everything it draws, which is larger.
  // config is for tilt effects and vectorExport; null means no tilt and the default tolerance.
  // capType and isClosedShape (join the last point to the first) apply to the clean edge only.
  [[nodiscard]] static InkPath BuildBrushOutline(std::span<const StrokePoint> points,
                                                 const Brush& brush,
                                                 const InkingConfig* config = nullptr,
                                                 CapType capType = CapType::Round,
                                                 bool isClosedShape = false);

  // The same with the colors of the brush, for SVG and PDF: layers of plain colors, bottom first.
  // Brush::opacity is not in them; apply it to all layers together. Paper grain
  // becomes an even, lighter tone.
  [[nodiscard]] static std::vector<OutlineLayer> BuildBrushOutlineLayers(
      std::span<const StrokePoint> points, const Brush& brush, const InkingConfig* config = nullptr,
      CapType capType = CapType::Round, bool isClosedShape = false);

  // A color in the form capsules carry: premultiplied alpha, packed into 32 bits.
  [[nodiscard]] static uint32_t PackGpuColor(ColorRgba color) noexcept {
    return PackPremultipliedGpuColor(color);
  }
};

}  // namespace Folio

#endif  // FOLIO_ENGINE_INK_ENGINE_HPP_
