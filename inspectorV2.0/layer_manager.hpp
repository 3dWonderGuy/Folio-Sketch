#pragma once
/**
 * =========================================================================================
 * @file inspectorV2.0/layer_manager.hpp
 * @brief Unified Dual-Layer Manager (Live Inking Fast-Path + Standard Canvas Document)
 * =========================================================================================
 *
 * Responsibilities:
 *   1. Owns the InputManager and configures device routing.
 *   2. Bypass System (Fast Path): Feeds raw Stylus/Mouse packets directly to Folio::InkEngine
 *      and renders live wet strokes on the unbuffered hardware scanout overlay (<2ms).
 *   3. Standard Canvas (Document Layer): On pen lift (UP), commits finished stroke geometry
 *      into the permanent document model, and triggers standard canvas redraw.
 *   4. Touch Navigation: Translates document canvas when finger drag occurs.
 */

#include <vector>
#include <deque>
#include <chrono>
#include <functional>
#include <memory>
#include <imgui.h>
#include "pipelines/raster/surface_material.hpp"
#include "engine/ink_engine.hpp"
#include "engine/effects/snow_simulation.hpp"
#include "pipelines/fill/region_fill.hpp"
#include "pipelines/raster/ink_raster.hpp"
#include "folio_backends/common/gl_capsule_renderer.hpp"
#include "folio_backends/common/gl_raster_dab_renderer.hpp"
#include "folio_backends/common/gl_fill_renderer.hpp"
#include "inspectorV2.0/writing_test.hpp"
#include "inspectorV2.0/input_manager.hpp"
#include "inspectorV2.0/ui/inspector_gui.hpp"

namespace Folio::V2 {

struct CanvasState {
    float panX = 0.0f;
    float panY = 0.0f;
    float zoom = 1.0f;                   ///< 1.0 = physical size
    float pxPerMm = 96.0f / 25.4f;       ///< Framebuffer pixels per millimetre, set by the host

    /// Framebuffer pixels per world unit (world units are millimetres)
    [[nodiscard]] float Scale() const noexcept { return zoom * pxPerMm; }
    Folio::ColorRgba paperColor = Folio::ColorRgba(23, 26, 31, 255); // Dark Charcoal (#171A1F)
};

struct DocumentStroke {
    std::vector<Folio::StrokePoint> points;
    uint32_t color = 0;
    float baseWidth = 1.0f;          ///< Brush size the recipe was built with
    Folio::Backends::CapsuleBrush brush{};
    Folio::Brush recipe{};
    std::vector<Folio::CapsuleInstance> customInstances{};
    std::vector<uint32_t> coatEnds{}; ///< Coat boundaries in customInstances
    double finishTimestampSec = 0.0; ///< Pen-up time (input clock); 0 while unfinished

    // Solid fill, drawn under the stroke
    std::vector<Folio::Point2D> fillLoop;   ///< Empty when not filled
    Folio::InfillStyle fill{};
    Folio::StrokePattern pattern = Folio::StrokePattern::Solid;
    bool hideOutline = false;               ///< Fill only: the edge is feathered instead
    Folio::FillGeometry fillGeometry{};     ///< Cache built from fillLoop and fill
    float fillScale = 0.0f;                 ///< Pixels per mm the cache was built for
    std::vector<std::vector<Folio::Point2D>> fillHoles;
    bool isFillObject = false;              ///< A bucket fill: its own object, with no ink of its own
    uint32_t id = 0;                        ///< Given when a fill first needs to refer to the stroke
    std::vector<uint32_t> borderIds;        ///< Fill objects: the strokes around it

    bool isRasterStroke = false;
    Folio::RasterBrushConfig rasterBrush{};
    std::vector<Folio::RasterDabInstance> rasterDabs{};
};

class LayerManager {
public:
    LayerManager();
    ~LayerManager();

    [[nodiscard]] InspectorGui& GetInspectorGui() noexcept { return m_inspectorGui; }
    [[nodiscard]] const InspectorGui& GetInspectorGui() const noexcept { return m_inspectorGui; }

    // Input Manager Access
    InputManager& GetInputManager() noexcept { return m_inputManager; }
    const InputManager& GetInputManager() const noexcept { return m_inputManager; }

    // Ingest normalized pointer sample
    void ProcessPointer(const PointerPacket& packet);

    // Live Inking (Bypass Fast Path)
    Folio::InkEngine& GetLiveEngine() noexcept { return m_liveEngine; }
    [[nodiscard]] bool IsLiveInkingActive() const noexcept;

    /// True while a live-animated stroke is being drawn or its post-pen-up settling window is running.
    [[nodiscard]] bool HasActiveAnimations() const noexcept;
    /// Current time in the same clock domain as StrokePoint::timestampSec.
    [[nodiscard]] double NowStrokeClockSec() const noexcept;

    // Active Stroke Style & Multi-Coat Recipe
    /// What the next stroke is drawn with: brush, width and colour
    [[nodiscard]] Folio::Brush& GetPen() noexcept { return m_pen; }
    [[nodiscard]] const Folio::Brush& GetPen() const noexcept { return m_pen; }
    [[nodiscard]] Folio::Backends::CapsuleBrush& GetActiveBrush() noexcept { return m_activeBrush; }
    [[nodiscard]] const Folio::Backends::CapsuleBrush& GetActiveBrush() const noexcept { return m_activeBrush; }
    void SetPen(Folio::Brush brush) { // picking a brush keeps your width, colour and line pattern
        brush.widthMm = m_pen.widthMm;
        brush.color = m_pen.color;
        brush.pattern = m_pen.pattern;
        m_pen = std::move(brush);
        ApplyRecipeBrushSettings();
    }
    /// Pushes recipe-level settings (opacity, grain, union, pressure/velocity/tilt) into the active brush, style and modeler.
    void ApplyRecipeBrushSettings();
    [[nodiscard]] int GetActivePresetIndex() const noexcept { return m_activePresetIndex; }
    void SetActivePresetIndex(int idx) noexcept { m_activePresetIndex = idx; }
    void RebuildDocumentCustomInstances();

    // Pro Studio: Canvas Material & Raster Dab Pipeline
    [[nodiscard]] Folio::SurfaceMaterial& GetCanvasMaterial() noexcept { return m_canvasMaterial; }
    [[nodiscard]] const Folio::SurfaceMaterial& GetCanvasMaterial() const noexcept { return m_canvasMaterial; }
    void SetCanvasMaterial(const Folio::SurfaceMaterial& mat) noexcept { m_canvasMaterial = mat; RebuildDocumentCustomInstances(); }
    [[nodiscard]] Folio::RasterBrushConfig& GetActiveRasterBrush() noexcept { return m_activeRasterBrush; }
    [[nodiscard]] const Folio::RasterBrushConfig& GetActiveRasterBrush() const noexcept { return m_activeRasterBrush; }
    [[nodiscard]] int GetActiveProPresetIndex() const noexcept { return m_activeProPresetIndex; }
    void SetActiveProPresetIndex(int idx) noexcept { m_activeProPresetIndex = idx; }
    [[nodiscard]] int GetActiveMaterialIndex() const noexcept { return m_activeMaterialIndex; }
    void SetActiveMaterialIndex(int idx) noexcept { m_activeMaterialIndex = idx; }
    [[nodiscard]] bool UseProRasterPipeline() const noexcept { return m_useProRasterPipeline; }
    void SetUseProRasterPipeline(bool enabled) noexcept { m_useProRasterPipeline = enabled; }
    [[nodiscard]] size_t GetLastRasterDabCount() const noexcept {
        return m_documentStrokes.empty() ? 0 : m_documentStrokes.back().rasterDabs.size();
    }

    // Last Stroke Raw Samples and Debug Points
    [[nodiscard]] const std::vector<Folio::StylusInputPoint>& GetLastRawSamples() const noexcept {
        return m_lastRawSamples;
    }
    /// Raw samples of the last stroke long enough to graph (taps do not replace it)
    [[nodiscard]] const std::vector<Folio::StylusInputPoint>& GetGraphRawSamples() const noexcept {
        return m_graphRawSamples;
    }
    [[nodiscard]] std::vector<Folio::StylusInputPoint>& GetMutableRawSamples() noexcept {
        return m_lastRawSamples;
    }
    [[nodiscard]] const std::vector<Folio::StrokePoint>& GetLastFinishedPoints() const noexcept {
        return m_lastFinishedPoints;
    }
    [[nodiscard]] const std::vector<Folio::StrokePoint>& GetLastRawModeledPoints() const noexcept {
        return m_lastRawModeledPoints;
    }
    void SetLastFinishedPoints(std::vector<Folio::StrokePoint> points);

    // Testbed vs Multi-Stroke Document Mode
    void SetTestbedMode(bool testbed) noexcept { m_isTestbedMode = testbed; }
    [[nodiscard]] bool IsTestbedMode() const noexcept { return m_isTestbedMode; }

    // Document Canvas
    [[nodiscard]] const CanvasState& GetCanvasState() const noexcept { return m_canvasState; }
    CanvasState& GetCanvasState() noexcept { return m_canvasState; }

    [[nodiscard]] const std::vector<DocumentStroke>& GetDocumentStrokes() const noexcept {
        return m_documentStrokes;
    }
    void AddDocumentStroke(DocumentStroke stroke);


    // Callbacks
    std::function<void()> onDocumentDirty; ///< Triggered when strokes commit or canvas pans

    void RenderGrid(int vpWidth, int vpHeight, const float* surfaceTransformMatrix);

    // Render Passes
    void RenderDocumentCanvas(int vpWidth, int vpHeight, const float* surfaceTransformMatrix = nullptr, bool renderStrokes = true);
    void RenderLiveInking(int vpWidth, int vpHeight, const float* surfaceTransformMatrix = nullptr);

    // Scissored FBO Presentation Engine (Binary State A / State B Machine)
    void RenderStateADocumentEngine(int vpWidth, int vpHeight, const float* surfaceTransformMatrix = nullptr, bool isSdlHost = false);
    void RenderStateBWetScanout(int vpWidth, int vpHeight, const float* surfaceTransformMatrix = nullptr);

    // Diagnostics & Modeler Replay
    void ReplayRawStroke();
    /// The stroke being drawn, or the last one, was snapped to a shape: detection has nothing left to do
    [[nodiscard]] bool IsStrokeSnapped() const noexcept {
        return m_isStrokeActive ? m_liveEngine.IsStrokeSnapped() : m_lastWasSnapped;
    }
    void HideLivePrediction() noexcept { m_liveEngine.HidePrediction(); }
    void InjectTestScribble();
    void LoadRepro114();

    // Drain any delayed pointer packets whose artificial latency time has elapsed
    bool FlushDelayedPackets();

    // UI Overlay (Dear ImGui HUD)
    void RenderImGui(int vpWidth, int vpHeight, const float* surfaceTransformMatrix = nullptr, bool isSdlHost = false);
    void UpdateHoldToSnap();   ///< Advances the hold timer; call before drawing a live stroke
    [[nodiscard]] bool IsHoldPending() const noexcept { return m_isStrokeActive && m_liveEngine.IsHoldPending(); }
    /// A resting pen sends no events, so frames must be driven by time: for the hold, and to drop an old tail
    [[nodiscard]] bool NeedsFramesWhileStill() const noexcept {
        return IsHoldPending() || (m_isStrokeActive && m_liveEngine.GetPredictedPoints().size() > 1);
    }
    void DrawHoldBar(int vpWidth, int vpHeight, const float* surfaceTransformMatrix);
    [[nodiscard]] bool HoldBarRect(int& x, int& y, int& w, int& h) const noexcept; ///< False while hidden
    void RefreshPanels(int vpWidth, int vpHeight, const float* surfaceTransformMatrix); ///< Mid-stroke UI update
    bool HandleTouchForImGui(float x, float y, InputPhase phase);

    /// True while the UI still needs frames: ImGui takes queued input one step per frame,
    /// so an event-driven host must keep drawing until it has caught up.
    [[nodiscard]] bool NeedsUiFrame() noexcept;
    void ShutdownImGui();

    void ClearDocument();

    /// While on, committed animated strokes keep moving and clouds keep snowing
    void SetPlayLive(bool on);
    [[nodiscard]] bool IsPlayingLive() const noexcept { return m_playLive; }
    [[nodiscard]] Folio::SnowSettings& GetSnowSettings() noexcept { return m_snow.settings; }

    // Shapes and fill
    void FillAt(double worldX, double worldY);      ///< Paint bucket: fills the enclosed area there
    void BeginMove(double worldX, double worldY);
    void ContinueMove(double worldX, double worldY);
    void EndMove() noexcept { m_moving.clear(); }
    void AddShape(const Folio::ShapeDefinition& shape, bool filled, bool outlined);
    void UpdateAddedShape(const Folio::ShapeDefinition& shape, bool filled, bool outlined); ///< The last AddShape
    [[nodiscard]] Folio::Point2D VisibleCanvasCenter() const noexcept;

    // Stylus Telemetry struct for HUD overlay
    struct StylusTelemetry {
        float screenX = 0.0f;
        float screenY = 0.0f;
        float worldX = 0.0f;
        float worldY = 0.0f;
        float pressure = 0.0f;
        float tiltX = 0.0f;
        float tiltY = 0.0f;
        double timestampSec = 0.0;
        float sampleRateHz = 0.0f;
        float inputLatencyMs = 0.0f;
        bool isHoverOrActive = false;

        float displayFps = 120.0f;
        float frameLatencyMs = 8.33f;
        float passDurationMs = 0.0f;
        float engineDrawMs = 0.0f;
        float swapWaitMs = 0.0f;
        float inputToSwapMs = 0.0f;
        float deliveryMs = 0.0f;   ///< Android: pen event to app
        float queueMs = 0.0f;      ///< Android: wait for the render thread
        float ingestMs = 0.0f;     ///< Android: stroke modeling for one frame's events
    };

    [[nodiscard]] const StylusTelemetry& GetStylusTelemetry() const noexcept { return m_telemetry; }
    [[nodiscard]] StylusTelemetry& GetMutableStylusTelemetry() noexcept { return m_telemetry; }
    [[nodiscard]] WritingTest& GetWritingTest() noexcept { return m_writingTest; }

private:
    InputManager                        m_inputManager;
    Folio::InkEngine                    m_liveEngine;
    Folio::Backends::GlCapsuleRenderer  m_capsuleRenderer;
    Folio::Backends::GlRasterDabRenderer m_rasterDabRenderer;
    Folio::Backends::GlFillRenderer     m_fillRenderer;
    size_t                              m_addedShapeIndex = SIZE_MAX;
    int                                 m_viewWidth = 1280, m_viewHeight = 800;

    CanvasState                         m_canvasState{};
    Folio::SurfaceMaterial               m_canvasMaterial = Folio::SurfaceMaterial::SketchbookFine();
    Folio::Backends::CapsuleBrush       m_activeBrush{};
    Folio::Brush                  m_pen{};
    Folio::RasterBrushConfig            m_activeRasterBrush = Folio::RasterDabBuilder::GetProBrushPreset(Folio::ProBrushPreset::HB_Pencil);
    int                                 m_activePresetIndex = 0;
    int                                 m_activeProPresetIndex = 0;
    int                                 m_activeMaterialIndex = 1;
    bool                                m_useProRasterPipeline = false;
    float                               m_animationTimeSec = 0.0f;

    std::vector<DocumentStroke>         m_documentStrokes;
    std::vector<Folio::StylusInputPoint>  m_lastRawSamples;
    std::vector<Folio::StylusInputPoint>  m_graphRawSamples;
    std::vector<Folio::StrokePoint>     m_lastRawModeledPoints;
    std::vector<Folio::StrokePoint>     m_lastFinishedPoints;

    StylusTelemetry                     m_telemetry{};
    WritingTest                         m_writingTest;
    double                              m_lastPacketTimeSec = 0.0;
    std::chrono::steady_clock::time_point m_lastPacketWall{};

    float  m_lastX = 0.0f;
    float  m_lastY = 0.0f;
    float  m_lastPressure = 0.5f;
    bool   m_isStrokeActive = false;
    bool   m_isTestbedMode = true;
    bool   m_glInitialized = false;
    bool   m_imguiInitialized = false;
    int m_uiSettleFrames = 0; // one frame after the queue empties, to show the result
    bool   m_touchCapturedByImGui = false;
    float  m_holdProgress = 0.0f;
    bool   m_playLive = false;
    double m_liveStartSec = 0.0;    ///< Steady clock
    double m_lastSnowStepSec = 0.0;
    Folio::SnowSimulation m_snow;
    bool   m_lastWasSnapped = false;
    bool   m_snowSceneDirty = true; ///< Strokes changed: clouds and solids must be read again
    Folio::FillRegion m_spread;     ///< Paint still flowing into a new fill
    uint32_t m_spreadId = 0;
    double m_spreadStartSec = 0.0;
    uint32_t m_nextStrokeId = 1;
    std::vector<size_t> m_moving;
    Folio::Point2D m_moveFrom;
    bool   m_snapRepaint = false;   ///< The freehand ink on screen must be replaced by the shape
    InspectorGui m_inspectorGui{};

    // Offscreen Document & UI FBO (State A / State B Presentation Engine)
    struct ScreenRect {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        bool valid = false;
    };

    unsigned int m_docFbo            = 0;
    unsigned int m_docTex            = 0;
    int          m_docWidth          = 0;
    int          m_docHeight         = 0;
    bool         m_docFboValid       = false;
    unsigned int m_wetComposeFbo     = 0;
    unsigned int m_wetComposeTex     = 0;
    int          m_wetComposeW       = 0;
    int          m_wetComposeH       = 0;
    unsigned int m_blitProgram       = 0;
    unsigned int m_blitVao           = 0;
    unsigned int m_blitVbo           = 0;
    int          m_locBlitTex        = -1;
    int          m_locBlitTransform  = -1;

    size_t       m_wetUploadedModeledCount = 0;
    ScreenRect   m_prevPredictionDirtyRect{};
    double       m_lastTelemetryHudUpdateSec = 0.0;
    std::chrono::steady_clock::time_point m_lastRenderTimePoint{};
    std::chrono::steady_clock::time_point m_lastImGuiFrameTime{};
    float        m_lastDeltaTime = 1.0f / 120.0f;

    void EnsureDocumentFbo(int w, int h);
    void ShutdownDocumentFbo();
    void BlitDocumentFboToFrontBuffer(const float* surfaceTransformMatrix, unsigned int srcTex = 0);
    void EnsureWetComposeFbo(int w, int h);
    void RefreshSettlingStroke();
    void RebuildSnowScene();
    static void ApplyTransformedScissor(const ScreenRect& logicalRect, int vpWidth, int vpHeight, const float* surfaceTransformMatrix);

    struct DelayedPacket {
        PointerPacket packet;
        std::chrono::steady_clock::time_point releaseTime;
    };
    std::deque<DelayedPacket>           m_delayedPackets;

    void EnsureGl();
    void EnsureImGui(int vpWidth, int vpHeight, bool isSdlHost = false);
    void InitInputRouting();
};

} // namespace Folio::V2
