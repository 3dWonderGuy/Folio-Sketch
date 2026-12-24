#pragma once
/**
 * =========================================================================================
 * @file include/folio_sketch/core/ink_config.hpp
 * @brief Self-Sustained Inking Physics, Smoothing, and Calibration Configuration
 * =========================================================================================
 *
 * Defines runtime tuning parameters structured into modular domains:
 * 1. Calibration    - Hardware digitizer pressure curve & deadzone thresholds
 * 2. Physics        - Google Ink Stroke Modeler spring-mass-damper ODE parameters
 * 3. Filters        - Tremor/wobble filter and loop contraction mitigation
 * 4. Prediction     - Forward Kalman latency prediction lookahead
 * 5. Dynamics       - Pressure, velocity, and tilt-dependent line width evaluation
 * 6. PostProcessing - Submerged disk conditioning and stroke simplification
 */

#include <cmath>
#include <algorithm>

namespace Folio {

/// A named speed-thinning setup, tuned by hand with a stylus. Fields match InkingConfig::Dynamics.
struct SpeedThinningPreset {
    const char* name;
    float startSpeed;           // mm/s
    float fullSpeed;            // mm/s
    float minWidthRatio;
    float speedSmoothingMs;
    float thinningDistanceMm;
    float recoveryDistanceMm;
};

inline constexpr SpeedThinningPreset kSpeedThinningPresets[] = {
    { "Preset 1 (full at 250 mm/s, thins over 10 mm)", 140.0f, 250.0f, 0.3f, 0.0f, 10.0f, 20.0f },
    { "Preset 2 (full at 300 mm/s, thins over 5 mm)",  140.0f, 300.0f, 0.3f, 0.0f,  5.0f, 20.0f },
};

struct InkingConfig {
    // -------------------------------------------------------------------------
    // 1. HARDWARE DIGITIZER CALIBRATION
    // -------------------------------------------------------------------------
    struct Calibration {
        bool  enablePressureCurve          = true;             // Enables deadzone, saturation, and gamma mapping on raw stylus pressure
        float pressureGamma                = 1.0f;             // Power-law exponent: <1.0 soft touch (thicker earlier), >1.0 firm touch
        float pressureDeadzoneMin          = 0.02f;            // Hardware pressure threshold [0,1] below which touch is treated as zero (ignores hovering noise)
        float pressureSaturationMax        = 0.95f;            // Hardware pressure threshold [0,1] at which 100% maximum stroke pressure is reached
    } calibration;

    // -------------------------------------------------------------------------
    // 2. STROKE MODELER SPRING PHYSICS
    // -------------------------------------------------------------------------
    struct Physics {
        float springMassConstant           = 0.00007f;         // Spring stiffness k/m ratio (~0.000339): lower = tighter tracking, higher = smoother trailing
        float dragConstant                 = 160.0f;           // Damping coefficient gamma: prevents oscillation/overshoot around corners (like it is in honey)
        float minOutputRateHz              = 180.0f;           // Minimum physics update frequency; upsamples slow stylus movements to eliminate stepped corners
        float endOfStrokeStoppingDistanceMm = 0.01f;           // Euclidean distance threshold to consider the trailing pen tip fully settled at stroke lift (for internal model system)
        int   endOfStrokeMaxIterations     = 40;               // Maximum relaxation iterations executed on pen-up (Hard limit on interations to avoid infinite loops in case of numerical instability)
        // Pen pauses. A pen that stops mid-stroke (at a corner) lets the spring pull the tip back onto it,
        // which draws a hook when the pen leaves again. So the model's clock stops while the pen rests.
        float restTimeLimitMs              = 8.0f;             // How much of one pause the model sees. Higher = tip settles back more (hook); 0 = fix off
        float restRadiusMm                 = 0.05f;            // Movement smaller than this is resting. Raise if a jittery pen still hooks; too high affects slow writing
        bool  enableAngleUpsampling        = true;             // Inserts intermediate vertices on sharp turn, prevents corner cutting
        float maxEstimatedAngleRad         = 0.06f;            // Angular turn threshold (~3.4 deg) triggering intermediate curve subdivision
        bool  useStrokeNormalProjection    = false;            // Projects spring-mass offset perpendicular to stroke tangent to mitigate corner cutting (recommended for high-damping, low-mass configurations)
    } physics;

    // -------------------------------------------------------------------------
    // 3. MOTION FILTERS (Tremor & Loop Mitigation) (settings pretunred for most natural sub 5ms latency stylus writing experience)
    // -------------------------------------------------------------------------
    struct Filters {
        // Hand Tremor / Noise Smoother
        bool  enableWobble                 = false;             // Enables Google Ink wobble filter to cancel micro-tremor jitter at slow speeds
        float wobbleTimeoutSec             = 0.04f;            // Time window (seconds) to hold and smooth slow stationary pen jitters
        float wobbleSpeedFloor             = 1.31f;            // Speed threshold (mm/s) below which 100% maximum tremor smoothing is applied
        float wobbleSpeedCeiling           = 1.44f;            // Speed threshold (mm/s) above which wobble smoothing fades completely to 0%

        // Speed-Based Loop Contraction Mitigation (Disabled by default)
        bool  enableLoopMitigation         = false;            // Preserves intended tight cursive loops from being shrunk by spring damping
        float loopSpeedLowerBound          = 25.0f;            // Speed threshold (mm/s) where loop contraction mitigation begins taking effect
        float loopSpeedUpperBound          = 400.0f;           // Speed threshold (mm/s) where full loop contraction mitigation strength is reached
        float loopStrengthAtLowerSpeed     = 1.0f;             // Interpolation weight at lower speed bound (1.0 = standard spring-mass behavior)
        float loopStrengthAtUpperSpeed     = 0.0f;             // Interpolation weight at upper speed bound (0.0 = pull position directly to raw input)
        float loopMinSpeedWindowSec        = 0.04f;            // Temporal window (seconds) used to sample minimum pen speed for loop classification
    } filters;

    // -------------------------------------------------------------------------
    // 4. FORWARD LATENCY PREDICTION
    // -------------------------------------------------------------------------
    struct Prediction {
        bool  enable                       = true;             // Predicts stroke trajectory ahead of physical digitizer events to reduce perceived latency
        float durationMs                   = 5.0f;             // Lookahead time (milliseconds) (2ms for low-latency stylus, 5ms for low latency setup,10ms for everything else)
        float accelerationWeight           = 0.0f;             // Weight on acceleration (0.0 = constant velocity, suppresses wild overshoot on direction changes)
        float jerkWeight                   = 0.0f;             // Weight on jerk (higher values induce high-frequency oscillations / jitter)
        float processNoise                 = 0.067f;           // Process noise variance for Kalman filter
        float measurementNoise             = 0.25f;            // Measurement noise variance (higher = filters out noisy digitizer jitters)
        int   minStableIteration           = 4;                // Minimum iterations before predictor outputs extrapolation
        float minCatchupVelocity           = 0.01f;            // Minimum catchup velocity (mm/s)
        
        // Dynamic suppression & stabilization
        bool  suppressOnTurns              = true;             // Suppress/cut prediction lookahead during sharp angular direction changes
        float turnSuppressionThresholdRad  = 0.52359877f;      // Angular turning delta (~30 deg) above which prediction is suppressed
        float maxCurvatureCosTheta         = 0.866f;           // Dot product cos(theta) threshold (~30 deg): sharp turns below this cut prediction lookahead to eliminate whiskers
        float minSpeedMmPerSec             = 5.0f;             // Speed threshold (mm/s) below which prediction lookahead is faded out to prevent stationary jitter
        bool  taperTip                     = true;             // Gradually tapers radius towards the predicted tip to eliminate visual popping/snapping
        float tipTaperRatio                = 0.3f;             // Minimum radius multiplier at the tip of the prediction (relative to base radius)

        // Distance-attenuated alpha fade of the predicted tail (the further ahead, the less confident)
        bool  fadeEnable                   = true;             // Fades the predicted tail's alpha with distance from the confirmed tip
        float fadeStartMm                  = 0.4f;             // Predicted travel (mm) before the fade begins (avoids a jarring fade on short predictions)
        float fadeEndAlpha                 = 0.0f;             // Alpha multiplier reached at the far end of the prediction
    } prediction;

    // -------------------------------------------------------------------------
    // 5. DYNAMIC LINE WIDTH & TILT DYNAMICS
    // -------------------------------------------------------------------------
    struct Dynamics {
        bool  usePressure                  = true;             // Modulates line width dynamically according to calibrated stylus pressure
        bool  useVelocity                  = true;            // Modulates line width dynamically according to pen travel velocity (fountain pen thinning)
        bool  useTilt                      = false;            // Modulates line width and shading spread according to stylus inclination angle
        float minWidthMultiplier           = 0.2f;             // Minimum line width fraction relative to baseWidth at zero pressure or max velocity
        float maxWidthMultiplier           = 1.5f;             // Maximum line width fraction relative to baseWidth at 100% saturation pressure
        float maxTiltWidthMultiplier       = 2.8f;             // Maximum width expansion factor when stylus is tilted flat (e.g., pencil side shading)
        float tiltDeadzoneRad              = 0.22f;            // Angular tilt threshold (~12.6 deg from upright) below which tilt modulation is ignored
        float tiltMaxAngleRad              = 1.05f;            // Angular tilt threshold (~60 deg from upright) at which maximum shading width is reached
        // Speed thinning. Speeds are on-screen mm/s, distances are on-screen mm (world mm * zoom).
        float velocityDeadzoneSpeed        = 140.0f;            // At or below this speed the line stays at 100% width (normal writing)
        float velocityThinningMaxSpeed     = 250.0f;           // At or above this speed thinning is at its maximum
        float velocityMinWidthRatio        = 0.3f;             // Width fraction [0.05, 1.0] at maximum thinning
        float speedSmoothingMs             = 0.0f;            // Time filter on pen speed; absorbs event timestamp jitter (0 = off)
        float thinningDistanceMm           = 10.0f;             // Travel over which the line thins (short = reacts fast)
        float recoveryDistanceMm           = 20.0f;            // Travel over which it fattens again (long = no bulge after corners)
        bool  useAccelerationFiltering     = true;             // Enables inertial speed filtering bounded by physical acceleration and deceleration limits
        float maxAccelerationMmPerSec2     = 3500.0f;          // Maximum physical acceleration ceiling (mm/s^2) for velocity thinning transitions
        float maxDecelerationMmPerSec2     = 2500.0f;          // Asymmetric deceleration limit (mm/s^2) preventing sudden line blooming upon pen deceleration
        bool  useCornerCompensation        = true;             // Enables turn-rate speed compensation to suppress corner bloat at sharp vertices
        float cornerCompensationThresholdRad = 0.52359877f;    // Angular delta threshold (~30 deg) above which corner velocity attenuation begins
        float timeDwellMultiplier          = 0.0f;             // Dwell-time flow accumulation rate (0 = Mode A: stationary-locked, >0 = Mode B: time-accumulating spray/bleed)
        bool  enableSpatialSlopeClamping   = true;             // Enables cone-slope clamp (dr/ds) to prevent radius blooming during low-displacement movements
        float maxRadiusSlopePerMm          = 0.35f;            // Spatial cone-slope clamp (dr/ds) ceiling in mm (e.g. 0.05 tight.. 10.0 unconstrained)
        bool  enableGaussianRadiusSmoothing = true;            // Post-evaluates stroke radius profile with Gaussian filter to round off sharp peaks
        float radiusSmoothingKernelSigmaMm = 1.0f;             // Spatial Gaussian kernel standard deviation (mm) along stroke arc-length
        int   radiusSmoothingPasses        = 2;                // Number of radius smoothing iterations (rounds sharp peaks into smooth hills)
        float tailTaperLengthMm            = 0.0f;             // Arc length (mm) at stroke tail over which radius tapers down to minWidth (0 = disabled)
        float tailTaperPower               = 1.0f;             // Taper falloff exponent (1.0 = linear taper, >1.0 = rapid tip falloff)
    } dynamics;

    // -------------------------------------------------------------------------
    // 6. POINT CONDITIONING & SIMPLIFICATION
    // -------------------------------------------------------------------------
    struct PostProcessing {
        bool  stationaryEnvelopment        = true;             // Prunes redundant interior points where center distance ds <= radius delta |dr|
        bool  enableSimplification         = false;            // Decimates redundant collinear vertices upon stroke completion (RDP algorithm)
        float simplificationToleranceMm    = 0.015f;           // Maximum perpendicular distance error (mm) permitted during RDP curve decimation
        float simplificationMaxTurnDeg     = 4.0f;             // Maximum angular chord deviation (degrees) permitted during curve simplification
        float simplificationRadiusTolerance = 0.08f;           // Maximum relative radius change permitted before retaining a simplified vertex
        float minTurnAngleForJointCapDeg   = 3.0f;             // Minimum corner turning angle required before generating round pivot joint caps
    } postProcessing;

    // -------------------------------------------------------------------------
    // 7. SHAPE SNAPPING & RECOGNITION
    // -------------------------------------------------------------------------
    struct ShapeSnapping {
        bool  enableHoldToSnap             = true;             // Enables gesture hold-dwell detection to trigger geometric shape snapping
        float holdDwellDurationSec         = 0.5f;             // Stationary hold dwell duration (seconds) required to trigger shape snapping
        float movementThresholdMm          = 1.5f;             // Maximum movement radius (mm) allowed during the dwell window to be considered stationary
        float loopClosureGapMm             = 5.0f;             // Maximum gap distance (mm) between stroke endpoints to qualify as a closed loop
        float lineStraightnessRatio        = 0.02f;            // Max extra path length as a fraction of the endpoint distance to count as a straight line
        float circleFitToleranceRatio      = 0.12f;            // Max normalized RMS radial deviation for Circle
        float circleAspectTolerance        = 0.18f;            // Max eccentricity (|a - b| / max(a, b)) for Circle vs Ellipse, or side equality for Square vs Rectangle
        float ellipseFitToleranceRatio     = 0.14f;            // Max normalized RMS radial deviation for Ellipse
        float triangleFitToleranceRatio    = 0.09f;            // Max normalized RMS edge deviation for Triangle
        float rectangleFitToleranceRatio   = 0.09f;            // Max normalized RMS edge deviation for Rectangle
        float squareFitToleranceRatio      = 0.09f;            // Max normalized RMS edge deviation for Square
        float rightTriangleToleranceDeg    = 12.0f;            // A triangle corner this close to 90 deg snaps to exactly 90
        float pentagonFitTolerance         = 0.12f;            // Max outline mismatch for Pentagon (0 disables)
        float starFitTolerance             = 0.14f;            // Max outline mismatch for Star, outline or five-stroke pentagram (0 disables)
        float heartFitTolerance            = 0.14f;            // Max outline mismatch for Heart (0 disables)
        float quadFitToleranceRatio        = 0.10f;            // Max normalized RMS edge deviation for irregular Quad (Trapezoid / Parallelogram)
        float polygonCornerAngleThresholdDeg = 45.0f;          // Minimum angular change (degrees) at RDP vertices to qualify as a polygon corner
        float rectAngleToleranceDeg        = 18.0f;          // Max corner deviation from 90 deg to promote Parallelogram -> Rectangle
        float axisSnapAngleDeg             = 6.0f;           // Snap orientation to 0/45/90 deg if within this angle (0 = disabled)
        float winnerMarginRatio            = 0.10f;          // Minimum confidence lead (0.10 = 10%) required to beat a competing shape cleanly
    } shapeSnapping;
};

} // namespace Folio
