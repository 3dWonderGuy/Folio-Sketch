// Every setting of the inking engine, in one struct: InkingConfig. Hand it to InkEngine::SetConfig.
// The defaults are tuned for handwriting with a stylus, so most apps change very little.
//
// These settings belong to the pen hardware and the hand. How a particular line looks (width,
// color, coats) belongs to the Brush instead: engine/brush/brush.hpp.
//
// The parts follow a stroke from pen down to pen up:
//   calibration    cleans up the raw pressure
//   physics        smooths the pen path
//   filters        optional extra smoothing
//   prediction     draws a little ahead of the pen to hide screen delay
//   dynamics       turns pressure, speed and tilt into line width
//   postProcessing tidies the finished stroke
//   shapeSnapping  turns a held stroke into a shape
//
// Distances in "mm" are world millimeters, the units of your document. "On-screen mm" is world mm
// times the zoom factor: the distance the hand actually moved, whatever the zoom.

#ifndef FOLIO_CORE_INK_CONFIG_HPP_
#define FOLIO_CORE_INK_CONFIG_HPP_

namespace Folio {

// All the settings together. InkingConfig{} holds the defaults, so an app sets only what it wants
// to change.
struct InkingConfig {
  // -------------------------------------------------------------------------------------------
  // Raw pen pressure, 0 to 1
  // -------------------------------------------------------------------------------------------
  struct Calibration {
    // false: pressure is used as the pen reports it, and the three values below are ignored.
    bool enablePressureCurve = true;

    // Shape of the response. Below 1 the line thickens early (soft feel), above 1 late (firm).
    float pressureGamma = 1.0f;

    // Pressure at or below this counts as none. Hides the noise of a barely touching pen.
    float pressureDeadzoneMin = 0.02f;

    // Pressure at or above this counts as full.
    float pressureSaturationMax = 0.95f;
  } calibration;

  // -------------------------------------------------------------------------------------------
  // Path smoothing: the ink behaves like a small weight pulled along by the pen on a spring
  // -------------------------------------------------------------------------------------------
  struct Physics {
    // Mass divided by spring stiffness. Lower follows the pen tighter, higher trails smoother.
    float springMassConstant = 0.00007f;

    // Damping. Higher stops the weight from swinging past corners.
    float dragConstant = 160.0f;

    // The fewest points per second the path is made of. Fills in slow or sparse input.
    float minOutputRateHz = 180.0f;

    // At pen up the ink keeps moving until it is this close to the pen, mm...
    float endOfStrokeStoppingDistanceMm = 0.01f;
    // ...or until it has taken this many steps.
    int endOfStrokeMaxIterations = 40;

    // A pen that stops mid-stroke, at a corner, lets the ink settle back onto it, which draws a
    // hook when the pen moves on. So the simulation's clock stops after this much of a pause.
    // Higher lets the ink settle more (more hook). 0 turns this off.
    float restTimeLimitMs = 8.0f;
    // Movement smaller than this counts as resting, mm. Raise it if a shaky pen still hooks;
    // too high affects slow writing.
    float restRadiusMm = 0.05f;

    // Adds points on sharp turns, so corners are not cut off.
    bool enableAngleUpsampling = true;
    // A turn sharper than this between two inputs gets extra points, radians (about 3.4 degrees).
    float maxEstimatedAngleRad = 0.06f;

    // Keeps only the sideways part of the trailing, to cut corners less. It is always on when
    // filters.enableLoopMitigation is.
    bool useStrokeNormalProjection = false;
  } physics;

  // -------------------------------------------------------------------------------------------
  // Optional extra smoothing, both off by default
  // -------------------------------------------------------------------------------------------
  struct Filters {
    // Wobble filter: steadies the small shake of a slowly moving hand.
    bool enableWobble = false;
    float wobbleTimeoutSec = 0.04f;    // How long input is averaged over, seconds
    float wobbleSpeedFloor = 1.31f;    // Below this speed it works fully, mm/s
    float wobbleSpeedCeiling = 1.44f;  // Above this speed it does nothing, mm/s

    // Loop mitigation: keeps small handwritten loops from shrinking. Between the two speeds the
    // strength goes from the first value to the second. 1 means normal smoothing, 0 means the
    // ink goes straight to the pen.
    bool enableLoopMitigation = false;
    float loopSpeedLowerBound = 25.0f;   // mm/s
    float loopSpeedUpperBound = 400.0f;  // mm/s
    float loopStrengthAtLowerSpeed = 1.0f;
    float loopStrengthAtUpperSpeed = 0.0f;
    float loopMinSpeedWindowSec = 0.04f;  // The pen speed is judged over this long, seconds
  } filters;

  // -------------------------------------------------------------------------------------------
  // Prediction: a short tail drawn ahead of the pen, replaced as real input arrives
  // -------------------------------------------------------------------------------------------
  struct Prediction {
    bool enable = true;

    // How far ahead to guess, ms. About 2 for a fast pen and screen, 5 typical, 10 for slow ones.
    // 0 guesses nothing and only draws the ink that is still catching up with the pen.
    float durationMs = 5.0f;

    // How the guess is made (a Kalman filter). Weights of 0 assume a steady speed, which does
    // not overshoot when the pen changes direction.
    float accelerationWeight = 0.0f;
    float jerkWeight = 0.0f;
    float processNoise = 0.067f;       // How much the real pen is expected to change course
    float measurementNoise = 0.25f;    // How shaky the input is: higher follows it less closely
    int minStableIteration = 4;        // Inputs needed before guessing starts
    float minCatchupVelocity = 0.01f;  // mm/s

    // No tail while the pen turns, or it sticks out past the corner. Two checks do this:
    bool suppressOnTurns = true;
    float turnSuppressionThresholdRad = 0.52359877f;  // The latest turn exceeds this (30 degrees)
    float maxCurvatureCosTheta = 0.866f;  // Or the last three points bend: cosine below this

    // Shortens the tail as the line bends, instead of only all or nothing: full length on a
    // straight line, none once the bend reaches turnSuppressionThresholdRad.
    bool shortenOnTurns = true;
    // For shortenOnTurns: the bend is the angle between the last two stretches of line, each this
    // long in on-screen mm. Longer reacts to wider curves, and later.
    float turnStretchMm = 1.0f;

    // How far ahead of the pen the tail may reach on top of speed x durationMs, mm.
    float extraReachMm = 0.3f;

    // Drop the tail when no pen sample has arrived for this long, ms. It was guessed for a moment
    // that has passed. 0 keeps it until the next sample. See InkEngine::DropStalePrediction().
    float staleAfterMs = 30.0f;

    // No tail below this pen speed, mm/s, so a resting pen does not flicker.
    float minSpeedMmPerSec = 5.0f;

    // Narrows the tail toward its tip.
    bool taperTip = true;
    float tipTaperRatio = 0.3f;  // Narrowest the tip gets, as a fraction of the line width
    float tipMaxSlope = 0.5f;    // Most radius lost per mm of tail, so a short tail stays blunt

    // Fades the tail out, because the further ahead, the less certain it is.
    bool fadeEnable = true;
    float fadeStartMm = 0.4f;   // The fade begins this far along the tail, mm
    float fadeEndAlpha = 0.0f;  // Opacity at the far end, 0 to 1
  } prediction;

  // -------------------------------------------------------------------------------------------
  // Line width
  // -------------------------------------------------------------------------------------------
  struct Dynamics {
    // Which pen inputs change the width. The Brush has the same three switches. Pressure and
    // speed work only if both say yes; tilt works if either does.
    bool usePressure = true;
    bool useVelocity = true;
    bool useTilt = false;

    // Line width at no pressure and at full pressure, as a fraction of the brush width.
    float minWidthMultiplier = 0.2f;
    float maxWidthMultiplier = 1.5f;

    // Tilt: upright up to the first angle, then widening until the second, where the width is
    // multiplied by this much.
    float maxTiltWidthMultiplier = 2.8f;
    float tiltDeadzoneRad = 0.22f;  // About 13 degrees from upright
    float tiltMaxAngleRad = 1.05f;  // About 60 degrees from upright
    // Steadies jittery tilt readings: the tilt changes gradually as the pen travels, in on-screen
    // mm. 0 = off
    float tiltSmoothingDistanceMm = 3.0f;

    // Speed thinning, like a fountain pen. Speeds are on-screen mm/s.
    float velocityDeadzoneSpeed = 140.0f;     // Up to this speed the line keeps its full width
    float velocityThinningMaxSpeed = 250.0f;  // From this speed it is at its thinnest
    float velocityMinWidthRatio = 0.3f;       // The thinnest, as a fraction of the width
    float speedSmoothingMs = 0.0f;            // Averages the speed over time. 0 = off
    // The width changes gradually as the pen travels, in on-screen mm.
    float thinningDistanceMm = 10.0f;  // To get thinner: short reacts fast
    float recoveryDistanceMm = 20.0f;  // To get wide again: long avoids blobs after corners

    // Zoomed in, the hand moves a short way along a thick line, so every change of the width would
    // look sharp. There it is spread over this many line widths. At a zoom of 1 or less it changes
    // nothing. 0 = off
    float zoomedWidthSmoothing = 4.0f;

    // Every stroke starts thin and grows to its real width, like that of a fountain pen. A pen
    // presses hard from its first sample, so without this a flick starts with a blob. The thin part
    // is this many line widths long, and longer for a pen that lands while it moves: by the way it
    // goes in startTaperMs. A mark shorter than that is thinned less, so a dot stays a dot. Only
    // with usePressure. Both 0 = off
    float startTaperWidths = 1.5f;
    float startTaperMs = 18.0f;
    float startTaperMinRatio = 0.15f;  // How thin it starts, as a fraction of the width

    // Applied at pen up: smooths bumps in the width along the stroke.
    bool enableGaussianRadiusSmoothing = true;
    float radiusSmoothingKernelSigmaMm = 1.0f;  // How far along the stroke it averages, mm
    int radiusSmoothingPasses = 2;

    // Applied at pen up: narrows the end of the stroke over this length, mm. 0 = off.
    float tailTaperLengthMm = 0.0f;
    float tailTaperPower = 1.0f;  // 1 narrows evenly, higher narrows mostly near the tip
  } dynamics;

  // -------------------------------------------------------------------------------------------
  // The finished stroke
  // -------------------------------------------------------------------------------------------
  struct PostProcessing {
    // Removes points that add nothing, to make the saved stroke smaller.
    bool enableSimplification = true;
    float simplificationToleranceMm = 0.02f;      // How far the line may move, mm
    float simplificationMaxTurnDeg = 6.0f;        // A point where it bends more than this is kept
    float simplificationRadiusTolerance = 0.08f;  // So is one where the width changes more (8%)
    // Draws a curve through the points of a finished stroke instead of straight pieces, so that
    // round parts stay round after points were removed. Changes only how it is drawn, not what is
    // stored.
    bool enableCurveSmoothing = true;
    float curveSmoothingMaxTurnDeg = 3.0f;  // How far each piece may turn: less is rounder
    // Also hand back the line as it was before the pen-up clean-up (FinishedStrokeData::
    // rawModeledPoints). Off, a stored stroke holds only its final line: about half the memory.
    bool keepRawPoints = false;
  } postProcessing;

  // -------------------------------------------------------------------------------------------
  // Shapes: draw one, hold the pen still, and it snaps into a clean shape
  // -------------------------------------------------------------------------------------------
  struct ShapeSnapping {
    bool enableHoldToSnap = true;
    float holdDwellDurationSec = 0.5f;  // How long the pen must hold still, seconds
    float movementThresholdMm = 1.5f;   // Movement up to this is still "still", on-screen mm
    float minShapeLengthMm = 5.0f;      // A shorter line never snaps: a tap or a tiny mark, mm
    // After the snap, with the pen still down: true lets the pen resize and turn the shape, false
    // keeps it exactly as it snapped.
    bool resizeAfterSnap = true;

    // A stroke whose ends are this close is treated as closed, mm.
    float loopClosureGapMm = 5.0f;

    // How well the stroke must match each shape. The fit values are the average miss as a
    // fraction of the shape's size: higher accepts sloppier drawings. 0 disables the shapes so
    // marked.
    float lineStraightnessRatio = 0.02f;  // Extra length over a straight line allowed
    float circleFitToleranceRatio = 0.12f;
    float circleAspectTolerance = 0.20f;  // How unequal the sides may be for a circle or square
    float ellipseFitToleranceRatio = 0.14f;
    float triangleFitToleranceRatio = 0.09f;
    float rectangleFitToleranceRatio = 0.09f;
    float squareFitToleranceRatio = 0.09f;
    float quadFitToleranceRatio = 0.10f;  // Trapezoid and parallelogram
    float pentagonFitTolerance = 0.12f;   // 0 disables
    float starFitTolerance = 0.28f;       // 0 disables. Loose: a star has many corners to get wrong
    float heartFitTolerance = 0.14f;      // 0 disables

    float rightTriangleToleranceDeg = 12.0f;       // A corner this close to 90 becomes exactly 90
    float rectAngleToleranceDeg = 18.0f;           // Corners this close to 90 make it a rectangle
    float polygonCornerAngleThresholdDeg = 45.0f;  // A bend sharper than this is a corner
  } shapeSnapping;

  // Outlines for SVG, PDF and the clipboard (InkEngine::BuildBrushOutline).
  struct VectorExport {
    // How far the outline of a pen line may stray from the true edge of the ink, mm. Higher gives a
    // smaller file with coarser curves. SVG text rounds to 0.01 mm, so much lower gains nothing.
    float toleranceMm = 0.005f;
  } vectorExport;
};

}  // namespace Folio

#endif  // FOLIO_CORE_INK_CONFIG_HPP_
