#pragma once
/**
 * =========================================================================================
 * @file include/folio_sketch/engine/ink_engine.hpp
 * @brief Core Vector Inking Engine & Stroke Modeler Orchestrator
 * =========================================================================================
 *
 * Single facade orchestrating the stylus input lifecycle:
 * 
 * 1. LIFECYCLE EXECUTION ORDER:
 *    a. BeginStroke(...)    : Stylus touch-down. Initializes the engine
 *    b. IngestSamples(...)  : Stylus move (batch). Feeds all sub-frame hardware digitizer. (For Pen)
 *       OR AppendPoint(...) : Stylus move (discrete). Feeds a single point. Preferred for mouse.
 *    c. Render / VSync Tick : The renderer requests LiveCapsuleSpan() / PredictedCapsuleSpan().
 *                             Geometry & Kalman prediction are evaluated lazily on demand.
 *    d. FinishStroke()      : Stylus touch-up. Runs stroke simplification/smoothing and
 *                             returns FinishedStrokeData for layer persistence.
 *    e. CancelStroke()      : Discards in-flight stroke data without output.
 *
 * 2. IngestSamples vs AppendPoint:
 *    - IngestSamples: High-throughput batch API. Captures high-frequency digitizer samples
 *      (240Hz+) without per-point caller overhead.
 *    - AppendPoint: Single-point API for discrete events, tests, and backwards compatibility.
 */

#include <vector>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <optional>

#include "pipelines/vector/ink_path.hpp"
#include "pipelines/vector/ink_generator.hpp"
#include "core/ink_stroke_data.hpp"
#include "core/ink_config.hpp"
#include "core/shape_types.hpp"
#include "engine/brush/brush.hpp"
#include "pipelines/capsule/ink_capsule.hpp"
#include "pipelines/raster/ink_raster.hpp"

namespace ink::stroke_model {
    struct Result;
}

namespace Folio {

class InkPhysicsBridge;

/**
 * @struct FinishedStrokeData
 * @brief Completed inking stroke container encapsulating collision segments and modeled centerline.
 *        Rendering geometry (capsules, vector outlines, raster dabs) is built on demand.
 */
struct FinishedStrokeData {
    Brush                  brush;            ///< What it was drawn with
    std::vector<Segment1D>       liveSegments;
    ShapeDefinition              shape;            ///< Set when the stroke was snapped to a shape
    std::vector<StrokePoint>     rawModeledPoints; ///< Modeler points before simplification / Gaussian smoothing
    std::vector<StrokePoint>     modeledPoints;    ///< Post-processed centerline points

    FinishedStrokeData() = default;
};

class InkEngine {
public:
    InkEngine();
    ~InkEngine();

    // Prevent accidental copying or slicing of live engine state and physics solver buffers
    InkEngine(const InkEngine&) = delete;            // Non-copyable
    InkEngine& operator=(const InkEngine&) = delete; // Non-copy-assignable
    InkEngine(InkEngine&&) = delete;                 // Non-movable
    InkEngine& operator=(InkEngine&&) = delete;      // Non-move-assignable

    // -------------------------------------------------------------------------
    // 1. INKING LIFECYCLE
    // -------------------------------------------------------------------------

    /**
     * @brief Initiates a new live vector stroke gesture.
     *
     * @param worldX Initial stylus X position in physical millimeters.
     * @param worldY Initial stylus Y position in physical millimeters.
     * @param pressure Initial contact pressure [0.0, 1.0].
     * @param timeSec Monotonic event timestamp in seconds.
     * @param brush How the stroke looks. It is copied, so it may change afterwards.
     * @param zoomScale Current viewport zoom factor.
     * @param tiltX Stylus tilt angle along X axis in radians.
     * @param tiltY Stylus tilt angle along Y axis in radians.
     */
    void BeginStroke(double worldX, double worldY, float pressure, double timeSec,
                     const Brush& brush, float zoomScale = 1.0f,
                     float tiltX = 0.0f, float tiltY = 0.0f);

    /**
     * @brief Ingests continuous motion telemetry from stylus or mouse.
     *
     * @param worldX Current stylus X position in millimeters.
     * @param worldY Current stylus Y position in millimeters.
     * @param pressure Current contact pressure [0.0, 1.0].
     * @param timeSec Monotonic event timestamp in seconds.
     * @param tiltX Current stylus tilt X.
     * @param tiltY Current stylus tilt Y.
     */
    void AppendPoint(double worldX, double worldY, float pressure, double timeSec,
                     float tiltX = 0.0f, float tiltY = 0.0f);

    /**
     * @brief Packet-oriented entry point: begins a stroke from a raw digitizer packet.
     */
    void BeginStroke(const StylusInputPoint& sample, const Brush& brush, float zoomScale = 1.0f) {
        BeginStroke(sample.x, sample.y, sample.pressure, sample.timestampSec, brush, zoomScale,
                    sample.tiltX, sample.tiltY);
    }

    /**
     * @brief Packet-oriented entry point: ingests a whole batch of raw digitizer packets
     *        (e.g. an Android MotionEvent's historical samples plus its current sample).
     *
     * Every sample is fed to the modeler in order, so no hardware sample is dropped. Capsule
     * and prediction geometry is rebuilt lazily once per batch, not once per sample.
     */
    void IngestSamples(std::span<const StylusInputPoint> samples) {
        for (const StylusInputPoint& s : samples) {
            AppendPoint(s.x, s.y, s.pressure, s.timestampSec, s.tiltX, s.tiltY);
        }
    }

    /**
     * @brief Finalizes the active stroke gesture upon pointer lift.
     * @return FinishedStrokeData The completed stroke package ready for layer commitment.
     */
    FinishedStrokeData FinishStroke();

    /**
     * @brief Discards the active in-flight stroke without generating output.
     */
    void CancelStroke();

    /// Removes the predicted tail until the next point arrives (the pen is lifting)
    void HidePrediction() noexcept;

    // -------------------------------------------------------------------------
    // SHAPE SNAPPING (while the pen is still down)
    // Manual: call SnapStroke() on your own trigger, or run your own recognizer on
    // GetLiveModeledPoints() and hand the result to ReplaceStroke().
    // Automatic: call UpdateHoldToSnap() every frame; timing comes from config.shapeSnapping.
    // Once replaced, the stroke ignores further pen movement and finishes as replaced.
    // -------------------------------------------------------------------------

    /// Replaces the live stroke with the given points. False without an active stroke or with < 2 points.
    bool ReplaceStroke(std::vector<StrokePoint> points);

    /// Recognizes the live stroke and replaces it if it is a shape. type is None if nothing was done.
    ShapeRecognitionResult SnapStroke();

    /// Snaps to a shape you chose yourself. Until FinishStroke, further pen movement resizes and
    /// rotates it about its centre (a line's end follows the pen instead).
    bool SnapToShape(const ShapeDefinition& shape);
    /// Moves the snapped shape, for example with a second finger
    void MoveSnappedShape(double dxMm, double dyMm);
    /// kind is None unless the stroke was snapped to a shape
    [[nodiscard]] const ShapeDefinition& GetSnappedShape() const noexcept { return m_snapShape; }

    /// Snaps once the pen has rested for holdDwellDurationSec. nowSec uses the clock of the pen events.
    /// @return how far the hold has progressed, 0 to 1
    float UpdateHoldToSnap(double nowSec);

    /// True while a resting pen could still trigger a snap, so the host must keep calling UpdateHoldToSnap
    [[nodiscard]] bool IsHoldPending() const noexcept {
        return m_isStrokeActive && m_config.shapeSnapping.enableHoldToSnap && !m_isSnapped && !m_holdSpent;
    }
    [[nodiscard]] bool IsStrokeSnapped() const noexcept { return m_isSnapped; }

    // -------------------------------------------------------------------------
    // 2. STATE & GEOMETRY ACCESSORS
    // -------------------------------------------------------------------------

    [[nodiscard]] bool IsStrokeActive() const noexcept { return m_isStrokeActive; }             // is pen down?
    [[nodiscard]] const std::vector<StrokePoint>& GetLiveModeledPoints() const noexcept { return m_liveModeledPoints; } // current smoothed centerline
    [[nodiscard]] const std::vector<StrokePoint>& GetPredictedPoints() const noexcept;          // current predicted points
    [[nodiscard]] const std::vector<CapsuleInstance>& GetLiveCapsules() const noexcept;         // current live capsule segments
    [[nodiscard]] const std::vector<CapsuleInstance>& GetPredictedCapsules() const noexcept;    // current predicted capsule segments

    /// Zero-copy POD views handed straight to a GPU backend (see folio_backends/).
    [[nodiscard]] std::span<const CapsuleInstance> LiveCapsuleSpan() const noexcept { return GetLiveCapsules(); }
    [[nodiscard]] std::span<const CapsuleInstance> PredictedCapsuleSpan() const noexcept { return GetPredictedCapsules(); }
    void BuildLiveWetCapsules(std::vector<CapsuleInstance>& outCapsules) const;
    [[nodiscard]] const Brush& GetActiveBrush() const noexcept { return m_activeBrush; }

    // -------------------------------------------------------------------------
    // 3. CONFIGURATION MANAGEMENT
    // -------------------------------------------------------------------------

    void ResetToWorldMmDefaults();
    [[nodiscard]] InkingConfig& GetConfig() noexcept { return m_config; }
    [[nodiscard]] const InkingConfig& GetConfig() const noexcept { return m_config; }
    void SetConfig(const InkingConfig& config);
    void UpdatePhysicsParams();

    // -------------------------------------------------------------------------
    // 4. CENTRAL AUTHORITIES
    // -------------------------------------------------------------------------

    /**
     * @brief Centralized stroke outline computing authority (for SVG / PDF / Clipboard).
     */
    static InkPath BuildStrokeOutline(const std::vector<StrokePoint>& points,
                                      CapType capType = CapType::Round,
                                      StrokePattern pattern = StrokePattern::Solid,
                                      bool isStandardShape = false) {
        return InkGenerator::GenerateStroke(points, capType, pattern, isStandardShape);
    }

    /**
     * @brief Centralized GPU color packing helper (linear premultiplied RGBA).
     */
    [[nodiscard]] static uint32_t PackGpuColor(ColorRgba color) noexcept {
        return PackPremultipliedGpuColor(color);
    }

    /**
     * @brief Centralized GPU Capsule SDF segment instance computing authority.
     */
    static void BuildStrokeCapsules(std::span<const StrokePoint> points,
                                    uint32_t premulColorRgba,
                                    std::vector<CapsuleInstance>& outCapsules,
                                    StrokePattern pattern = StrokePattern::Solid,
                                    double nominalRadiusMm = 0.0) {
        CapsuleBuilder::BuildPatternedCapsules(points, premulColorRgba, pattern, outCapsules, nominalRadiusMm);
    }

    /**
     * @brief Convenience overload accepting ColorRgba and packing premultiplied RGBA internally.
     */
    static void BuildStrokeCapsules(std::span<const StrokePoint> points,
                                    ColorRgba color,
                                    std::vector<CapsuleInstance>& outCapsules,
                                    StrokePattern pattern = StrokePattern::Solid,
                                    double nominalRadiusMm = 0.0) {
        CapsuleBuilder::BuildPatternedCapsules(points, PackPremultipliedGpuColor(color), pattern, outCapsules, nominalRadiusMm);
    }

    /**
     * @brief Centralized Procreate-style Raster Dab & Smudge instance computing authority.
     */
    static void BuildStrokeRasterDabs(std::span<const StrokePoint> points,
                                      ColorRgba baseColor,
                                      const RasterBrushConfig& config,
                                      std::vector<RasterDabInstance>& outDabs,
                                      const InkingConfig* tiltConfig = nullptr) {
        RasterDabBuilder::BuildDabInstances(points, baseColor, config, outDabs,
                                            SurfaceMaterial::SmoothPaper(), tiltConfig);
    }

    // -------------------------------------------------------------------------
    // 5. BRUSH ORCHESTRATOR (delegating to BrushComposer)
    // -------------------------------------------------------------------------

    [[nodiscard]] static std::vector<Brush> GetBuiltInBrushPresets();
    [[nodiscard]] static Brush GetBrushPreset(BrushPreset preset);
    /// A brush definition as text to store with the document, and back again
    [[nodiscard]] static std::string SaveBrush(const Brush& brush);
    [[nodiscard]] static std::optional<Brush> LoadBrush(std::string_view text);

    /**
     * @brief The box around everything a finished brush stroke draws: notes, drips and lights
     *        reach past the centerline. Use it for selection, tapping and redraw areas.
     */
    [[nodiscard]] static BoundingBox2D ComputeBrushBounds(std::span<const StrokePoint> points,
                                                          const Brush& brush,
        const InkingConfig* tiltConfig = nullptr);

    /**
     * @brief Outline of a finished brush stroke, nib included, for hit testing and export.
     *        One closed contour per piece; fill or test it with the non-zero rule.
     */
    [[nodiscard]] static InkPath BuildBrushOutline(std::span<const StrokePoint> points,
                                                   const Brush& brush,
        const InkingConfig* tiltConfig = nullptr);

    static void BuildBrushCapsules(std::span<const StrokePoint> points,
                                   const Brush& brush,
                                   double currentTimeSec,
                                   std::vector<CapsuleInstance>& outInstances,
                                   double strokeEndTimeSec = 0.0,
        std::vector<uint32_t>* coatEnds = nullptr,
        const InkingConfig* tiltConfig = nullptr);  ///< For brush effects driven by tilt
    static BrushCoatSpec& AddBrushLayer(Brush& brush,
                                        std::string name,
                                        CoatRole role = CoatRole::BasePigment,
                                        float widthScale = 1.0f);
    static BrushCoatSpec& SetBrushLayerNib(BrushCoatSpec& coat,
                                           NibShape shape,
                                           float aspectRatio = 1.0f,
                                           float angleRad = 0.0f,
                                           bool followPath = false,
                                           float roundness = 1.0f,
                                           std::string customId = "");
    static BrushCoatSpec& BindBrushSignal(BrushCoatSpec& coat,
                                          ModulatorSource source,
                                          ModulatorTarget target,
                                          ModulatorWaveform waveform = ModulatorWaveform::Linear,
                                          float bias = 0.0f,
                                          float amplitude = 1.0f,
                                          float frequency = 1.0f);

    // -------------------------------------------------------------------------
    // 6. SHAPE RECOGNIZER (delegating to ShapeRecognizer)
    // -------------------------------------------------------------------------

    [[nodiscard]] ShapeRecognitionResult RecognizeShape(const std::vector<StrokePoint>& points) const;
    [[nodiscard]] static ShapeRecognitionResult RecognizeShape(const std::vector<StrokePoint>& points,
                                                               const InkingConfig& config);

private:
    /// Maps raw Google Modeler physics result to calibrated, dynamic StrokePoint
    StrokePoint ToStrokePoint(const ink::stroke_model::Result& res) const;

    /// The modeler's copy of a pen sample, on a clock that stops while the pen rests.
    /// False if the sample should not reach the modeler at all.
    bool ToModelSample(const StylusInputPoint& pt, StylusInputPoint& out);

    /// Ingests new physics samples into live centerline points
    void ProcessPhysicsResults(const std::vector<ink::stroke_model::Result>& results);

    /// Computes dab diameter for stationary tap/dot gestures
    [[nodiscard]] float EvaluateTapWidth(float pressure) const noexcept;

    /// Catches m_liveCapsules up with the newest modeled points when the GPU asks for them
    void SyncLiveCapsules() const;

    /// Extrapolates future centerline points lazily on demand
    void ComputePredictedPoints() const;

    /// Builds predictive GPU capsules + alpha fade from predicted points when the GPU asks for them
    void BuildPredictedCapsules() const;

    /// Caches zoom-scaled configuration parameters for tight loop evaluation
    void UpdateEvalConfig() noexcept;

    // Gesture State
    bool m_isStrokeActive = false;
    Brush m_activeBrush;
    InkingConfig m_config;
    InkingConfig m_evalConfig;
    float m_zoomScale = 1.0f;

    // Dynamics Temporal State (Acceleration filtering & Corner compensation)
    float m_modeledSpeedMmPerSec = 0.0f;
    float m_speedWidthFactor = 1.0f;
    double m_lastModeledTimeSec = 0.0;
    double m_lastPointTimeSec = 0.0;

    // Rest handling: see ToModelSample
    double m_modelTimeSec = 0.0;  ///< Clock the modeler runs on
    double m_fedTimeSec = 0.0;    ///< Real time of the last sample the modeler got
    double m_restUsedSec = 0.0;   ///< Rest time the modeler has seen in the current pause
    double m_restX = 0.0, m_restY = 0.0;
    float m_lastHeadingRad = 0.0f;
    bool m_hasHeading = false;
    float m_currentTurnAngleRad = 0.0f;

    /// Applies the pen's movement since the snap to the shape
    void AdjustSnappedShape(double worldX, double worldY);
    void RedrawSnappedShape();

    ShapeDefinition m_snapShape;        ///< Current shape, kind None when not snapped to one
    ShapeDefinition m_snapBase;         ///< The shape as it was snapped, before pen adjustment
    Point2D m_snapAnchor;               ///< Pen position at the snap
    Point2D m_snapOffset;               ///< Total MoveSnappedShape translation
    bool m_snapAdjusting = false;       ///< The pen has moved far enough to start adjusting
    float m_snapRadius = 0.0f;

    // Hold-to-snap state
    bool m_isSnapped = false;
    bool m_holdSpent = false;           ///< Already tried at this resting place
    double m_holdX = 0.0, m_holdY = 0.0;
    double m_holdSinceSec = 0.0;
    std::vector<StrokePoint> m_freehandPoints; ///< The stroke as drawn, kept when it is replaced

    // Geometry & Result Buffers
    std::vector<StylusInputPoint> m_activeStrokePoints;
    std::vector<StrokePoint> m_liveModeledPoints;
    std::vector<ink::stroke_model::Result> m_physicsResultsBuffer;
    mutable std::vector<ink::stroke_model::Result> m_predictionResultsBuffer;
    mutable std::vector<StrokePoint> m_predictedPointsBuffer;

    mutable std::vector<CapsuleInstance> m_liveCapsules;
    mutable std::vector<CapsuleInstance> m_predictedCapsules;
    mutable size_t m_validLiveSegments = 0; ///< Leading live capsules that are final (incremental build cursor)
    mutable bool m_capsulesDirty = false;   ///< Private lazy-cache guard for LiveCapsuleSpan() only
    mutable bool m_predictionDirty = false;
    mutable bool m_predictedCapsulesDirty = false; ///< Private lazy-cache guard for PredictedCapsuleSpan() only

    // Physics Engine Bridge
    std::unique_ptr<InkPhysicsBridge> m_physicsBridge;
};

} // namespace Folio
