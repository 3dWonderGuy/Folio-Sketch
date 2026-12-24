/**
 * =========================================================================================
 * @file inspectorV2.0/layer_manager.cpp
 * @brief Implementation of Unified Dual-Layer Manager (Live Inking + Standard Canvas)
 * =========================================================================================
 */

#include "inspectorV2.0/layer_manager.hpp"
#include <SDL3/SDL_log.h>
#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/testbed/testbed_samples.hpp"
#include "folio_backends/common/display_surface_transform.hpp"
#include <cmath>
#include <algorithm>
#include <imgui_internal.h>

#if defined(__ANDROID__)
#include <GLES3/gl3.h>
#elif defined(_WIN32)
#include "inspectorV2.0/gl_loader.hpp"
#else
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#endif
#include <backends/imgui_impl_opengl3.h>

namespace Folio::V2 {

LayerManager::LayerManager() {
    // Pen defaults come from StrokeStyle and InkingConfig, so editing those is enough
    const auto& dynamics = m_liveEngine.GetConfig().dynamics;
    m_activeStyle.usePressure = dynamics.usePressure;
    m_activeStyle.useVelocity = dynamics.useVelocity;
    m_activeStyle.useTilt     = dynamics.useTilt;
    m_activeStyle.color     = Folio::ColorRgba(0, 115, 255, 255); // Electric Blue
    m_activeBrush.opacity   = 1.0f;

    auto presets = Folio::InkEngine::GetBuiltInBrushPresets();
    if (!presets.empty()) {
        m_activeRecipe = presets[0];
    }

    InitInputRouting();
}

LayerManager::~LayerManager() {
    ShutdownImGui();
    ShutdownDocumentFbo();
    if (m_glInitialized) {
        m_capsuleRenderer.Shutdown();
        m_fillRenderer.Shutdown();
        m_rasterDabRenderer.Shutdown();
        m_glInitialized = false;
    }
}

namespace {
Folio::ColorRgba StrokeColor(uint32_t packed) {
    return Folio::ColorRgba(static_cast<uint8_t>(packed & 0xFF), static_cast<uint8_t>((packed >> 8) & 0xFF),
                            static_cast<uint8_t>((packed >> 16) & 0xFF), 255);
}
} // namespace

void LayerManager::InitInputRouting() {
    auto updateTelemetry = [this](const PointerPacket& pkt) {
        m_telemetry.screenX = pkt.x;
        m_telemetry.screenY = pkt.y;
        m_telemetry.worldX = (pkt.x - m_canvasState.panX) / m_canvasState.Scale();
        m_telemetry.worldY = (pkt.y - m_canvasState.panY) / m_canvasState.Scale();
        m_telemetry.pressure = pkt.pressure;
        m_telemetry.tiltX = pkt.tiltX;
        m_telemetry.tiltY = pkt.tiltY;
        m_telemetry.timestampSec = pkt.timestampSec;
        m_telemetry.isHoverOrActive = (pkt.phase != InputPhase::Up && pkt.phase != InputPhase::Cancel);

        if (m_lastPacketTimeSec > 0.0 && pkt.timestampSec > m_lastPacketTimeSec) {
            const double dt = pkt.timestampSec - m_lastPacketTimeSec;
            if (dt > 1e-5 && dt < 1.0) {
                const float instantHz = static_cast<float>(1.0 / dt);
                m_telemetry.sampleRateHz = (m_telemetry.sampleRateHz <= 0.0f)
                    ? instantHz
                    : (m_telemetry.sampleRateHz * 0.85f + instantHz * 0.15f);
                const float latency = static_cast<float>(dt * 1000.0);
                m_telemetry.inputLatencyMs = (m_telemetry.inputLatencyMs <= 0.0f)
                    ? latency
                    : (m_telemetry.inputLatencyMs * 0.85f + latency * 0.15f);
            }
        }
        m_lastPacketTimeSec = pkt.timestampSec;
        m_lastPacketWall = std::chrono::steady_clock::now();
    };

    // 1. Live Inking Fast Path (Bypass System)
    m_inputManager.onInkBegin = [this, updateTelemetry](const PointerPacket& pkt) {
        updateTelemetry(pkt);
        if (m_inspectorGui.moveTool) {
            BeginMove((pkt.x - m_canvasState.panX) / m_canvasState.Scale(),
                      (pkt.y - m_canvasState.panY) / m_canvasState.Scale());
            return;
        }
        // Fill tool: a tap fills instead of drawing
        if (m_inspectorGui.fillTool) {
            FillAt((pkt.x - m_canvasState.panX) / m_canvasState.Scale(),
                   (pkt.y - m_canvasState.panY) / m_canvasState.Scale());
            return;
        }
        if (!m_documentStrokes.empty()) { // drips still running: finish them now, later nothing refreshes them
            auto& last = m_documentStrokes.back();
            if (last.recipe.settlingDurationSec > 0.0f && last.finishTimestampSec > 0.0 && last.points.size() > 1) {
                Folio::InkEngine::BuildBrushCapsules(last.points, StrokeColor(last.color), last.baseWidth, last.recipe,
                    last.finishTimestampSec + last.recipe.settlingDurationSec + 1.0, last.customInstances,
                    last.finishTimestampSec, &last.coatEnds);
            }
        }
        m_isStrokeActive = true;
        m_wetUploadedModeledCount = 0;
        m_prevPredictionDirtyRect.valid = false;
        if (m_isTestbedMode) {
            m_documentStrokes.clear();
            m_addedShapeIndex = SIZE_MAX;
            m_docFboValid = false; // Force clean FBO bake for single-stroke testbed
            m_snowSceneDirty = true;
        }
        m_lastRawSamples.clear();
        m_lastX = pkt.x;
        m_lastY = pkt.y;
        m_lastPressure = pkt.pressure;

        const float worldX = (pkt.x - m_canvasState.panX) / m_canvasState.Scale();
        const float worldY = (pkt.y - m_canvasState.panY) / m_canvasState.Scale();

        Folio::StylusInputPoint sample{};
        sample.x = worldX;
        sample.y = worldY;
        sample.pressure = pkt.pressure;
        sample.tiltX = pkt.tiltX;
        sample.tiltY = pkt.tiltY;
        sample.timestampSec = pkt.timestampSec;
        sample.timeNs = static_cast<int64_t>(pkt.timestampSec * 1e9);
        m_lastRawSamples.push_back(sample);

        m_liveEngine.BeginStroke(
            worldX, worldY, pkt.pressure, pkt.timestampSec,
            m_activeStyle, m_canvasState.zoom,
            pkt.tiltX, pkt.tiltY
        );
    };

    m_inputManager.onInkMove = [this, updateTelemetry](const PointerPacket& pkt) {
        updateTelemetry(pkt);
        if (!m_moving.empty()) {
            ContinueMove((pkt.x - m_canvasState.panX) / m_canvasState.Scale(),
                         (pkt.y - m_canvasState.panY) / m_canvasState.Scale());
            return;
        }
        if (!m_isStrokeActive) return;
        m_lastX = pkt.x;
        m_lastY = pkt.y;
        m_lastPressure = pkt.pressure;

        const float worldX = (pkt.x - m_canvasState.panX) / m_canvasState.Scale();
        const float worldY = (pkt.y - m_canvasState.panY) / m_canvasState.Scale();

        Folio::StylusInputPoint sample{};
        sample.x = worldX;
        sample.y = worldY;
        sample.pressure = pkt.pressure;
        sample.tiltX = pkt.tiltX;
        sample.tiltY = pkt.tiltY;
        sample.timestampSec = pkt.timestampSec;
        sample.timeNs = static_cast<int64_t>(pkt.timestampSec * 1e9);
        // Diagnostic for far-away blips: a jump no hand makes between two events
        const auto& prev = m_lastRawSamples.empty() ? sample : m_lastRawSamples.back();
        if (std::hypot(sample.x - prev.x, sample.y - prev.y) > 40.0 && sample.timestampSec - prev.timestampSec < 0.02) {
            SDL_Log("far jump: %.1f,%.1f -> %.1f,%.1f mm in %.1f ms (pointer %d)", prev.x, prev.y, sample.x, sample.y,
                    (sample.timestampSec - prev.timestampSec) * 1000.0, static_cast<int>(pkt.pointerId));
        }
        m_lastRawSamples.push_back(sample);

        m_liveEngine.AppendPoint(
            worldX, worldY, pkt.pressure, pkt.timestampSec,
            pkt.tiltX, pkt.tiltY
        );
    };

    m_inputManager.onInkEnd = [this, updateTelemetry](const PointerPacket& pkt) {
        updateTelemetry(pkt);
        m_lastX = pkt.x;
        m_lastY = pkt.y;
        m_lastPressure = pkt.pressure;
        EndMove();

        if (m_isStrokeActive) {
            Folio::FinishedStrokeData fin = m_liveEngine.FinishStroke();
            if (fin.rawModeledPoints.size() >= 2 && m_lastRawSamples.size() >= 2) {
                m_lastRawModeledPoints = fin.rawModeledPoints;
                m_lastFinishedPoints = fin.modeledPoints;
                m_lastWasSnapped = fin.shape.kind != Folio::ShapeKind::None;
                m_graphRawSamples = m_lastRawSamples;
            }
            m_docFboValid = false; // the next stroke may start before a full pass re-bakes this one in
            if (m_isTestbedMode) {
                m_documentStrokes.clear();
            m_addedShapeIndex = SIZE_MAX;
            }
            if (!fin.modeledPoints.empty()) {
                DocumentStroke stroke;
                stroke.points = std::move(fin.modeledPoints);
                stroke.color  = Folio::InkEngine::PackGpuColor(m_activeStyle.color);
                stroke.brush  = m_activeBrush;
                stroke.recipe = m_activeRecipe;
                stroke.baseWidth = m_activeStyle.baseWidth;
                stroke.finishTimestampSec = pkt.timestampSec;
                stroke.pattern = m_activeStyle.pattern;
                if (m_useProRasterPipeline) {
                    stroke.isRasterStroke = true;
                    stroke.rasterBrush = m_activeRasterBrush;
                    Folio::RasterDabBuilder::BuildDabInstances(
                        stroke.points, m_activeStyle.color, stroke.rasterBrush,
                        stroke.rasterDabs, m_canvasMaterial
                    );
                } else if (!m_activeRecipe.empty()) {
                    Folio::InkEngine::BuildBrushCapsules(
                        stroke.points, m_activeStyle.color, m_activeStyle.baseWidth,
                        m_activeRecipe, NowStrokeClockSec(), stroke.customInstances,
                        stroke.finishTimestampSec
                    , &stroke.coatEnds);
                }
                m_documentStrokes.push_back(std::move(stroke));
            } else if (m_lastX > 0.0f) {
                const float worldX = (m_lastX - m_canvasState.panX) / m_canvasState.Scale();
                const float worldY = (m_lastY - m_canvasState.panY) / m_canvasState.Scale();
                DocumentStroke stroke;
                stroke.points.emplace_back(worldX, worldY, m_activeStyle.baseWidth * 0.5f, m_lastPressure);
                stroke.color  = Folio::InkEngine::PackGpuColor(m_activeStyle.color);
                stroke.brush  = m_activeBrush;
                stroke.recipe = m_activeRecipe;
                stroke.baseWidth = m_activeStyle.baseWidth;
                if (m_useProRasterPipeline) {
                    stroke.isRasterStroke = true;
                    stroke.rasterBrush = m_activeRasterBrush;
                    Folio::RasterDabBuilder::BuildDabInstances(
                        stroke.points, m_activeStyle.color, stroke.rasterBrush,
                        stroke.rasterDabs, m_canvasMaterial
                    );
                } else if (!m_activeRecipe.empty()) {
                    Folio::InkEngine::BuildBrushCapsules(
                        stroke.points, m_activeStyle.color, m_activeStyle.baseWidth,
                        m_activeRecipe, NowStrokeClockSec(), stroke.customInstances
                    , 0.0, &stroke.coatEnds);
                }
                m_documentStrokes.push_back(std::move(stroke));
            }

            m_isStrokeActive = false;
            m_snowSceneDirty = true;

            if (onDocumentDirty) {
                onDocumentDirty();
            }
        }
    };

    // 2. Touch Navigation (Translation / Pan & Zoom around focal centroid)
    m_inputManager.onCanvasTranslate = [this](float deltaX, float deltaY) {
        m_canvasState.panX += deltaX;
        m_canvasState.panY += deltaY;

        if (onDocumentDirty) {
            onDocumentDirty();
        }
    };

    m_inputManager.onCanvasZoom = [this](float focalX, float focalY, float zoomFactor) {
        const float oldZoom = m_canvasState.zoom;
        const float newZoom = std::clamp(oldZoom * zoomFactor, 0.1f, 10.0f);
        if (std::abs(newZoom - oldZoom) < 1e-4f) {
            return;
        }

        m_canvasState.panX = focalX - (focalX - m_canvasState.panX) * (newZoom / oldZoom);
        m_canvasState.panY = focalY - (focalY - m_canvasState.panY) * (newZoom / oldZoom);
        m_canvasState.zoom = newZoom;

        if (onDocumentDirty) {
            onDocumentDirty();
        }
    };
}

void LayerManager::ProcessPointer(const PointerPacket& packet) {
    if (m_inspectorGui.simulatedLatencyMs > 0.0f) {
        auto now = std::chrono::steady_clock::now();
        auto releaseTime = now + std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<float, std::milli>(m_inspectorGui.simulatedLatencyMs)
        );
        m_delayedPackets.push_back({ packet, releaseTime });
        FlushDelayedPackets();
        return;
    }

    // Flush any leftover packets before processing immediate packet
    FlushDelayedPackets();
    m_inputManager.ProcessPacket(packet);
}

bool LayerManager::FlushDelayedPackets() {
    if (m_delayedPackets.empty()) {
        return false;
    }

    auto now = std::chrono::steady_clock::now();
    bool processedAny = false;

    // If simulated latency was reset to 0, flush everything immediately
    const bool flushAll = (m_inspectorGui.simulatedLatencyMs <= 0.0f);

    while (!m_delayedPackets.empty()) {
        if (!flushAll && m_delayedPackets.front().releaseTime > now) {
            break;
        }
        auto pkt = m_delayedPackets.front().packet;
        m_delayedPackets.pop_front();
        m_inputManager.ProcessPacket(pkt);
        processedAny = true;
    }

    return processedAny;
}

bool LayerManager::IsLiveInkingActive() const noexcept {
    return m_isStrokeActive;
}

double LayerManager::NowStrokeClockSec() const noexcept {
    if (m_lastPacketWall.time_since_epoch().count() == 0) return m_lastPacketTimeSec;
    return m_lastPacketTimeSec + std::chrono::duration<double>(std::chrono::steady_clock::now() - m_lastPacketWall).count();
}

bool LayerManager::HasActiveAnimations() const noexcept {
    if (m_spreadId != 0) return true;
    if (IsHoldPending()) return true; // a resting pen sends no events, so frames must be driven by time
    if (m_playLive) {
        for (const auto& st : m_documentStrokes) {
            if (st.recipe.isAnimated || st.recipe.emitsSnow) return true;
        }
        if (m_snow.FallingCount() > 0) return true;
    }
    if (m_isStrokeActive && (m_activeRecipe.isAnimated || m_activeRecipe.settlingDurationSec > 0.0f)) {
        return true;
    }
    if (!m_documentStrokes.empty()) {
        const auto& st = m_documentStrokes.back();
        if (st.recipe.settlingDurationSec > 0.0f && st.finishTimestampSec > 0.0) {
            return (NowStrokeClockSec() - st.finishTimestampSec) < static_cast<double>(st.recipe.settlingDurationSec);
        }
    }
    return false;
}

void LayerManager::RefreshSettlingStroke() {
    if (m_isStrokeActive || m_documentStrokes.empty()) return;
    auto& st = m_documentStrokes.back();
    if (st.recipe.settlingDurationSec <= 0.0f || st.finishTimestampSec <= 0.0 || st.points.size() < 2) return;
    const double now = NowStrokeClockSec();
    // One extra rebuild after the window closes so the final resting pose is exact.
    if ((now - st.finishTimestampSec) > static_cast<double>(st.recipe.settlingDurationSec) + 0.1) return;
    Folio::InkEngine::BuildBrushCapsules(
        st.points, Folio::ColorRgba(
            static_cast<uint8_t>(st.color & 0xFF), static_cast<uint8_t>((st.color >> 8) & 0xFF),
            static_cast<uint8_t>((st.color >> 16) & 0xFF), 255),
        st.baseWidth, st.recipe, now, st.customInstances, st.finishTimestampSec
    , &st.coatEnds);
}

void LayerManager::ApplyRecipeBrushSettings() {
    m_activeBrush.opacity      = m_activeRecipe.opacity;
    m_activeBrush.grain        = m_activeRecipe.grain;
    m_activeBrush.grainScale   = m_activeRecipe.grainScale;
    m_activeBrush.unionOverlap = m_activeRecipe.unionOverlap || m_activeRecipe.opacity < 0.999f;
    m_activeStyle.usePressure  = m_activeRecipe.usePressure;
    m_activeStyle.useVelocity  = m_activeRecipe.useVelocity;
    m_activeStyle.useTilt      = m_activeRecipe.useTilt;
    auto cfg = m_liveEngine.GetConfig();
    cfg.dynamics.usePressure = m_activeRecipe.usePressure;
    cfg.dynamics.useVelocity = m_activeRecipe.useVelocity;
    cfg.dynamics.useTilt     = m_activeRecipe.useTilt;
    m_liveEngine.SetConfig(cfg);
}

void LayerManager::SetActiveBrush(const Folio::StrokeStyle& style, const Folio::Backends::CapsuleBrush& brush) {
    m_activeStyle = style;
    m_activeBrush = brush;
}

void LayerManager::EnsureGl() {
    if (!m_glInitialized) {
        m_capsuleRenderer.Init();
        m_fillRenderer.Init();
        m_rasterDabRenderer.Init();
        m_glInitialized = true;
    }
}

void LayerManager::EnsureImGui(int vpWidth, int vpHeight, bool isSdlHost) {
    if (!m_imguiInitialized && ImGui::GetCurrentContext() == nullptr) {
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
#if defined(__ANDROID__)
        if (io.BackendRendererUserData == nullptr) {
            ImGui_ImplOpenGL3_Init("#version 300 es");
        }
        io.FontGlobalScale = (vpWidth > 2000 || vpHeight > 2000) ? 2.2f : 1.4f;
#else
        if (!isSdlHost && io.BackendRendererUserData == nullptr) {
            ImGui_ImplOpenGL3_Init("#version 330 core");
        }
#endif
        ImGui::StyleColorsDark();
        m_imguiInitialized = true;
    } else {
        m_imguiInitialized = true;
    }

    ImGuiIO& io = ImGui::GetIO();
    // Do not overwrite DisplaySize on SDL3 host because ImGui_ImplSDL3_NewFrame manages window vs fb scale
    if (!isSdlHost && vpWidth > 0 && vpHeight > 0) {
        io.DisplaySize = ImVec2(static_cast<float>(vpWidth), static_cast<float>(vpHeight));
    }

    if (!isSdlHost) {
        auto now = std::chrono::steady_clock::now();
        if (m_lastImGuiFrameTime.time_since_epoch().count() > 0) {
            float dt = std::chrono::duration<float>(now - m_lastImGuiFrameTime).count();
            if (dt >= 0.0005f && dt <= 0.25f) {
                io.DeltaTime = dt;
            } else if (m_lastDeltaTime >= 0.0005f && m_lastDeltaTime <= 0.25f) {
                io.DeltaTime = m_lastDeltaTime;
            } else {
                io.DeltaTime = 1.0f / 120.0f;
            }
        } else {
            io.DeltaTime = (m_lastDeltaTime >= 0.0005f) ? m_lastDeltaTime : (1.0f / 120.0f);
        }
        m_lastImGuiFrameTime = now;
    }
}

/**
 * @brief Safely shuts down the ImGui OpenGL3 backend and context if active.
 * 
 * Verifies that the ImGui context exists and that the OpenGL3 renderer backend
 * has not already been shut down before calling ImGui_ImplOpenGL3_Shutdown()
 * to prevent assertion failures (IM_ASSERT(bd != nullptr)) on shutdown/exit.
 */
void LayerManager::ShutdownImGui() {
    if (m_imguiInitialized) {
        if (ImGui::GetCurrentContext() != nullptr) {
            ImGuiIO& io = ImGui::GetIO();
            // Only shutdown OpenGL3 backend if it is still registered and active
            if (io.BackendRendererUserData != nullptr) {
                ImGui_ImplOpenGL3_Shutdown();
            }
            ImGui::DestroyContext();
        }
        m_imguiInitialized = false;
    }
}

void LayerManager::RenderImGui(int vpWidth, int vpHeight, const float* surfaceTransformMatrix, bool isSdlHost) {
    EnsureImGui(vpWidth, vpHeight, isSdlHost);

    ImGui_ImplOpenGL3_SetSurfaceTransform(surfaceTransformMatrix);

    if (!isSdlHost) {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
    }

    bool dummyDirty = false;
    m_inspectorGui.Render(*this, vpWidth, vpHeight, dummyDirty);

    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void LayerManager::RefreshPanels(int vpWidth, int vpHeight, const float* surfaceTransformMatrix) {
    if (m_docFbo == 0) return;
    EnsureImGui(vpWidth, vpHeight, false);

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_docFbo);
    glViewport(0, 0, vpWidth, vpHeight);
    glDisable(GL_SCISSOR_TEST);

    ImGui_ImplOpenGL3_SetSurfaceTransform(nullptr);
    ImGui_ImplOpenGL3_NewFrame();
    ImGui::NewFrame();
    ImVec4 background = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
    background.w = 1.0f; // opaque, so old text does not show through
    ImGui::PushStyleColor(ImGuiCol_WindowBg, background);
    bool unused = false;
    m_inspectorGui.Render(*this, vpWidth, vpHeight, unused, /*panelsOnly=*/true);
    ImGui::PopStyleColor();
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glViewport(0, 0, vpWidth, vpHeight);
    for (const char* name : { "Inspector V2.0 Controls", "Live Stylus Telemetry" }) {
        const ImGuiWindow* window = ImGui::FindWindowByName(name);
        if (!window) continue;
        ScreenRect rect{ static_cast<int>(window->Pos.x), static_cast<int>(window->Pos.y),
                         static_cast<int>(std::ceil(window->Size.x)), static_cast<int>(std::ceil(window->Size.y)), true };
        ApplyTransformedScissor(rect, vpWidth, vpHeight, surfaceTransformMatrix);
        BlitDocumentFboToFrontBuffer(surfaceTransformMatrix);
    }
}

void LayerManager::UpdateHoldToSnap() {
    m_holdProgress = 0.0f;
    if (!m_isStrokeActive || m_liveEngine.IsStrokeSnapped()) return;
    m_holdProgress = m_liveEngine.UpdateHoldToSnap(NowStrokeClockSec());
    if (m_liveEngine.IsStrokeSnapped()) {
        m_holdProgress = 0.0f;
        m_snapRepaint = true;
        m_wetUploadedModeledCount = 0;
    }
}

bool LayerManager::HoldBarRect(int& x, int& y, int& w, int& h) const noexcept {
    // Hidden for the first quarter, so ordinary pauses in writing do not flash it
    if (!m_isStrokeActive || m_holdProgress <= 0.25f) return false;
    const float unit = m_canvasState.pxPerMm;
    w = static_cast<int>(22.0f * unit);
    h = static_cast<int>(2.0f * unit);
    x = static_cast<int>(m_lastX) - w / 2;
    y = static_cast<int>(m_lastY - 14.0f * unit); // above the pen, clear of the hand
    return true;
}

void LayerManager::DrawHoldBar(int vpWidth, int vpHeight, const float* surfaceTransformMatrix) {
    ScreenRect bar{};
    if (!HoldBarRect(bar.x, bar.y, bar.w, bar.h)) return;
    bar.valid = true;
    const auto fill = [&](const ScreenRect& rect, float r, float g, float b) {
        ApplyTransformedScissor(rect, vpWidth, vpHeight, surfaceTransformMatrix);
        glClearColor(r, g, b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    };
    fill(bar, 0.18f, 0.20f, 0.24f);
    bar.w = std::max(1, static_cast<int>(static_cast<float>(bar.w) * (m_holdProgress - 0.25f) / 0.75f));
    fill(bar, 0.20f, 0.85f, 0.35f);
    glDisable(GL_SCISSOR_TEST);
}

bool LayerManager::NeedsUiFrame() noexcept {
    if (!m_imguiInitialized || ImGui::GetCurrentContext() == nullptr) return false;
    if (ImGui::GetCurrentContext()->InputEventsQueue.Size > 0) {
        m_uiSettleFrames = 1;
        return true;
    }
    if (m_uiSettleFrames == 0) return false;
    --m_uiSettleFrames;
    return true;
}

bool LayerManager::HandleTouchForImGui(float x, float y, InputPhase phase) {
    // Only the render thread may create the UI (it owns the GL context); touches before the first frame pass through
    if (!m_imguiInitialized) return false;

    ImGuiIO& io = ImGui::GetIO();
    io.AddMousePosEvent(x, y);

    bool isHit = false;
    ImGuiContext* g = ImGui::GetCurrentContext();
    if (g != nullptr) {
        for (ImGuiWindow* w : g->Windows) {
            if (!w->WasActive || w->Hidden || (w->Flags & ImGuiWindowFlags_NoInputs))
                continue;
            if (x >= w->Pos.x && x <= (w->Pos.x + w->Size.x) &&
                y >= w->Pos.y && y <= (w->Pos.y + w->Size.y)) {
                isHit = true;
                break;
            }
        }
    }

    if (phase == InputPhase::Down) {
        m_touchCapturedByImGui = isHit;
        io.AddMouseButtonEvent(0, true);
    } else if (phase == InputPhase::Up || phase == InputPhase::Cancel) {
        io.AddMouseButtonEvent(0, false);
        bool wasCaptured = m_touchCapturedByImGui;
        m_touchCapturedByImGui = false;
        return wasCaptured || isHit;
    }

    return m_touchCapturedByImGui || isHit;
}

void LayerManager::RenderLiveInking(int vpWidth, int vpHeight, const float* surfaceTransformMatrix) {
    if (!m_isStrokeActive) return;
    UpdateHoldToSnap();

    bool isModeler = (m_inspectorGui.currentWorkspaceTab == 0);
    if (isModeler && !m_inspectorGui.showSolidMeshInModeler) return;

    EnsureGl();
    glViewport(0, 0, vpWidth, vpHeight);

    const auto& activePoints = m_liveEngine.GetLiveModeledPoints();
    const auto& predPoints   = m_liveEngine.GetPredictedPoints();

    std::vector<Folio::StrokePoint> combined(activePoints.begin(), activePoints.end());
    if (m_liveEngine.GetConfig().prediction.enable && predPoints.size() > 1) {
        combined.insert(combined.end(), predPoints.begin() + 1, predPoints.end());
    }

    if (combined.empty() && m_lastX > 0.0f) {
        combined.emplace_back(m_lastX, m_lastY, m_activeStyle.baseWidth * 0.5f, m_lastPressure);
    }

    if (combined.empty()) return;

    Folio::Backends::CanvasTransform transform(m_canvasState.panX, m_canvasState.panY, m_canvasState.Scale());

    if (m_useProRasterPipeline) {
        std::vector<Folio::RasterDabInstance> wetDabs;
        Folio::RasterDabBuilder::BuildDabInstances(
            combined, m_activeStyle.color, m_activeRasterBrush, wetDabs, m_canvasMaterial
        );
        m_rasterDabRenderer.UploadDabs(wetDabs);
        m_rasterDabRenderer.Render(
            transform, vpWidth, vpHeight, m_activeRasterBrush, m_canvasMaterial, surfaceTransformMatrix
        );
    } else if (!m_activeRecipe.empty() || m_activeStyle.pattern != Folio::StrokePattern::Solid) {
        std::vector<Folio::CapsuleInstance> wetInstances;
        std::vector<uint32_t> wetEnds;
        if (!m_activeRecipe.empty()) {
            Folio::InkEngine::BuildBrushCapsules(
                combined, m_activeStyle.color, m_activeStyle.baseWidth,
                m_activeRecipe, NowStrokeClockSec(), wetInstances
            , 0.0, &wetEnds);
        } else {
            Folio::InkEngine::BuildStrokeCapsules(combined, m_activeStyle.color, wetInstances, m_activeStyle.pattern,
                                                  0.5 * m_activeStyle.baseWidth);
        }
        m_capsuleRenderer.RenderCoats(wetInstances, wetEnds,
            transform, vpWidth, vpHeight,
            m_activeBrush, /*singlePassWet=*/!m_activeBrush.unionOverlap, surfaceTransformMatrix, m_activeRecipe.coats
        );
    } else {
        m_capsuleRenderer.RenderStroke(
            combined,
            Folio::InkEngine::PackGpuColor(m_activeStyle.color),
            transform,
            vpWidth, vpHeight,
            m_activeBrush,
            /*singlePassWet=*/true,
            surfaceTransformMatrix
        );
    }

    glFlush();
    DrawHoldBar(vpWidth, vpHeight, surfaceTransformMatrix);
}

namespace {

double SteadySec() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

} // namespace

void LayerManager::SetPlayLive(bool on) {
    if (on == m_playLive) return;
    m_playLive = on;
    if (on) m_liveStartSec = m_lastSnowStepSec = SteadySec();
    m_docFboValid = false;
    if (onDocumentDirty) onDocumentDirty();
}

// Clouds emit snow; all other ink, and filled areas, catch it
void LayerManager::RebuildSnowScene() {
    m_snow.BeginScene();
    for (const auto& stroke : m_documentStrokes) {
        if (stroke.recipe.emitsSnow && !stroke.isRasterStroke) {
            m_snow.AddCloud(stroke.points, 1.4f * stroke.baseWidth);
            continue;
        }
        if (!stroke.customInstances.empty()) {
            for (const auto& c : stroke.customInstances) {
                m_snow.AddSolid({ c.pointA.x, c.pointA.y }, { c.pointB.x, c.pointB.y }, std::max(c.radii.x, c.radii.y));
            }
        } else if (!stroke.hideOutline) {
            for (size_t i = 0; i < stroke.points.size(); ++i) {
                const auto& a = stroke.points[i > 0 ? i - 1 : 0];
                const auto& b = stroke.points[i];
                m_snow.AddSolid({ a.x, a.y }, { b.x, b.y }, b.r);
            }
        }
        for (size_t i = 0; i < stroke.fillLoop.size(); ++i) {
            m_snow.AddSolid(stroke.fillLoop[i], stroke.fillLoop[(i + 1) % stroke.fillLoop.size()], 0.0f);
        }
        for (const auto& hole : stroke.fillHoles) {
            for (size_t i = 0; i < hole.size(); ++i) m_snow.AddSolid(hole[i], hole[(i + 1) % hole.size()], 0.0f);
        }
    }
    m_snow.EndScene();
    m_snowSceneDirty = false;
}

// Part of the paper, so it is drawn before the ink
void LayerManager::RenderGrid(int vpWidth, int vpHeight, const float* surfaceTransformMatrix) {
    const float scale = std::max(m_canvasState.Scale(), 1e-4f);
    const float stepPx = std::clamp(10.0f * scale, 16.0f, 200.0f);
    const uint32_t color = Folio::InkEngine::PackGpuColor(Folio::ColorRgba(36, 42, 52, 255));

    std::vector<Folio::CapsuleInstance> lines;
    const auto add = [&](float ax, float ay, float bx, float by) { // screen pixels
        Folio::CapsuleInstance line{};
        line.pointA = { (ax - m_canvasState.panX) / scale, (ay - m_canvasState.panY) / scale };
        line.pointB = { (bx - m_canvasState.panX) / scale, (by - m_canvasState.panY) / scale };
        line.radii = { 0.5f / scale, 0.5f / scale };
        line.colorRgba = line.colorRgbaEnd = color;
        lines.push_back(line);
    };
    const auto first = [&](float pan) { return std::fmod(std::fmod(pan, stepPx) + stepPx, stepPx); };
    for (float x = first(m_canvasState.panX); x < vpWidth; x += stepPx) add(x, 0.0f, x, static_cast<float>(vpHeight));
    for (float y = first(m_canvasState.panY); y < vpHeight; y += stepPx) add(0.0f, y, static_cast<float>(vpWidth), y);

    const Folio::Backends::CanvasTransform transform(m_canvasState.panX, m_canvasState.panY, scale);
    m_capsuleRenderer.UploadInstances(lines);
    m_capsuleRenderer.Render(transform, vpWidth, vpHeight, Folio::Backends::CapsuleBrush{}, false, surfaceTransformMatrix);
}

void LayerManager::RenderDocumentCanvas(int vpWidth, int vpHeight, const float* surfaceTransformMatrix, bool renderStrokes) {
    EnsureGl();
    RefreshSettlingStroke();
    m_viewWidth = vpWidth;
    m_viewHeight = vpHeight;
    glViewport(0, 0, vpWidth, vpHeight);

    glClearColor(
        static_cast<float>(m_canvasState.paperColor.r) / 255.0f,
        static_cast<float>(m_canvasState.paperColor.g) / 255.0f,
        static_cast<float>(m_canvasState.paperColor.b) / 255.0f,
        static_cast<float>(m_canvasState.paperColor.a) / 255.0f
    );
    glClear(GL_COLOR_BUFFER_BIT);
    RenderGrid(vpWidth, vpHeight, surfaceTransformMatrix);

    bool isModeler = (m_inspectorGui.currentWorkspaceTab == 0);
    bool shouldRenderStrokes = renderStrokes && (!isModeler || m_inspectorGui.showSolidMeshInModeler);

    if (shouldRenderStrokes) {
        Folio::Backends::CanvasTransform transform(m_canvasState.panX, m_canvasState.panY, m_canvasState.Scale());

        const double liveSec = m_playLive ? SteadySec() - m_liveStartSec : 0.0;

        for (auto& stroke : m_documentStrokes) {
            if (!stroke.fillLoop.empty()) {
                if (stroke.fillScale != m_canvasState.Scale()) {
                    stroke.fillScale = m_canvasState.Scale();
                    Folio::BuildFill(stroke.fillLoop, stroke.fill, stroke.fillGeometry,
                                     stroke.hideOutline ? 1.0 / m_canvasState.Scale() : 0.0, stroke.fillHoles);
                }
                const Folio::FillGeometry& fill = stroke.fillGeometry;
                const double flowed = stroke.id == m_spreadId && m_spreadId != 0
                                          ? (SteadySec() - m_spreadStartSec) / 0.45 : 1.0;
                if (flowed < 1.0) { // the paint is still on its way
                    Folio::ColorRgba ink = stroke.fill.color;
                    const Folio::Backends::CapsuleBrush layer{ .opacity = ink.a / 255.0f, .unionOverlap = true };
                    ink.a = 255;
                    std::vector<Folio::CapsuleInstance> paint;
                    Folio::BuildSpreadInstances(m_spread, 1.0 - (1.0 - flowed) * (1.0 - flowed),
                                                Folio::InkEngine::PackGpuColor(ink), paint);
                    m_capsuleRenderer.UploadInstances(paint);
                    m_capsuleRenderer.Render(transform, vpWidth, vpHeight, layer, false, surfaceTransformMatrix);
                    continue;
                }
                if (stroke.id == m_spreadId) m_spreadId = 0;
                m_fillRenderer.Render(fill.mesh, transform, vpWidth, vpHeight, surfaceTransformMatrix);
                if (!fill.lines.empty()) {
                    const Folio::Backends::CapsuleBrush layer{ .opacity = fill.lineOpacity,
                                                               .unionOverlap = fill.lineOpacity < 1.0f };
                    m_capsuleRenderer.UploadInstances(fill.lines);
                    m_capsuleRenderer.Render(transform, vpWidth, vpHeight, layer, false, surfaceTransformMatrix);
                }
            }
            if (stroke.hideOutline) continue;
            if (m_playLive && stroke.recipe.isAnimated && !stroke.isRasterStroke && stroke.points.size() > 1) {
                // With no end time the recipe treats the stroke as still being drawn, so it keeps moving
                std::vector<Folio::CapsuleInstance> frame;
                std::vector<uint32_t> frameEnds;
                Folio::InkEngine::BuildBrushCapsules(stroke.points, StrokeColor(stroke.color), stroke.baseWidth,
                                                     stroke.recipe, stroke.points.back().timestampSec + liveSec, frame, 0.0, &frameEnds);
                m_capsuleRenderer.RenderCoats(frame, frameEnds,
                    transform, vpWidth, vpHeight, stroke.brush, /*singlePassWet=*/false,
                                         surfaceTransformMatrix, stroke.recipe.coats);
                continue;
            }
            if (stroke.isRasterStroke && !stroke.rasterDabs.empty()) {
                m_rasterDabRenderer.UploadDabs(stroke.rasterDabs);
                m_rasterDabRenderer.Render(
                    transform, vpWidth, vpHeight,
                    stroke.rasterBrush, m_canvasMaterial, surfaceTransformMatrix
                );
            } else if (!stroke.customInstances.empty()) {
                m_capsuleRenderer.RenderCoats(stroke.customInstances, stroke.coatEnds,
                    transform, vpWidth, vpHeight,
                    stroke.brush, /*singlePassWet=*/false, surfaceTransformMatrix, stroke.recipe.coats
                );
            } else if (stroke.pattern != Folio::StrokePattern::Solid) {
                std::vector<Folio::CapsuleInstance> dashes;
                Folio::InkEngine::BuildStrokeCapsules(stroke.points, stroke.color, dashes, stroke.pattern);
                m_capsuleRenderer.UploadInstances(dashes);
                m_capsuleRenderer.Render(
                    transform, vpWidth, vpHeight,
                    stroke.brush, /*singlePassWet=*/false, surfaceTransformMatrix
                );
            } else {
                m_capsuleRenderer.RenderStroke(
                    stroke.points,
                    stroke.color,
                    transform,
                    vpWidth, vpHeight,
                    stroke.brush,
                    /*singlePassWet=*/false,
                    surfaceTransformMatrix
                );
            }
        }

        // Snow lies on top of everything it landed on
        if (m_snowSceneDirty) RebuildSnowScene();
        if (m_playLive) {
            const double now = SteadySec();
            m_snow.Step(now - m_lastSnowStepSec);
            m_lastSnowStepSec = now;
        }
        std::vector<Folio::CapsuleInstance> snow;
        m_snow.BuildInstances(snow, /*falling=*/m_playLive);
        if (!snow.empty()) {
            m_capsuleRenderer.UploadInstances(snow);
            m_capsuleRenderer.Render(transform, vpWidth, vpHeight, Folio::Backends::CapsuleBrush{}, false,
                                     surfaceTransformMatrix);
        }
    }

    glFlush();
}

void LayerManager::EnsureDocumentFbo(int w, int h) {
    if (w <= 0 || h <= 0) return;
    EnsureGl();

    if (!m_blitProgram) {
#if defined(__ANDROID__)
        const char* header = "#version 300 es\nprecision highp float;\n";
#else
        const char* header = "#version 330 core\n";
#endif
        std::string vsSrc = std::string(header) +
            "layout(location = 0) in vec2 aPos;\n"
            "uniform mat4 uSurfaceTransform;\n"
            "out vec2 vUv;\n"
            "void main() {\n"
            "    vUv = aPos * 0.5 + 0.5;\n"
            "    gl_Position = uSurfaceTransform * vec4(aPos, 0.0, 1.0);\n"
            "}\n";
        std::string fsSrc = std::string(header) +
            "in vec2 vUv;\n"
            "uniform sampler2D uTex;\n"
            "out vec4 fragColor;\n"
            "void main() {\n"
            "    fragColor = texture(uTex, vUv);\n"
            "}\n";

        auto compile = [](GLenum type, const char* src) -> GLuint {
            GLuint s = glCreateShader(type);
            glShaderSource(s, 1, &src, nullptr);
            glCompileShader(s);
            return s;
        };

        GLuint vs = compile(GL_VERTEX_SHADER, vsSrc.c_str());
        GLuint fs = compile(GL_FRAGMENT_SHADER, fsSrc.c_str());
        m_blitProgram = glCreateProgram();
        glAttachShader(m_blitProgram, vs);
        glAttachShader(m_blitProgram, fs);
        glLinkProgram(m_blitProgram);
        glDeleteShader(vs);
        glDeleteShader(fs);

        m_locBlitTex       = glGetUniformLocation(m_blitProgram, "uTex");
        m_locBlitTransform = glGetUniformLocation(m_blitProgram, "uSurfaceTransform");

        static constexpr float kQuad[12] = {
            -1.0f, -1.0f,
             1.0f, -1.0f,
             1.0f,  1.0f,
            -1.0f, -1.0f,
             1.0f,  1.0f,
            -1.0f,  1.0f
        };
        glGenVertexArrays(1, &m_blitVao);
        glGenBuffers(1, &m_blitVbo);
        glBindVertexArray(m_blitVao);
        glBindBuffer(GL_ARRAY_BUFFER, m_blitVbo);
        glBufferData(GL_ARRAY_BUFFER, sizeof(kQuad), kQuad, GL_STATIC_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
    }

    if (m_docFbo && m_docWidth == w && m_docHeight == h) {
        return;
    }

    if (!m_docFbo) glGenFramebuffers(1, &m_docFbo);
    if (!m_docTex) glGenTextures(1, &m_docTex);

    glBindTexture(GL_TEXTURE_2D, m_docTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_docFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_docTex, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glBindTexture(GL_TEXTURE_2D, 0);

    m_docWidth    = w;
    m_docHeight   = h;
    m_docFboValid = false;
}

void LayerManager::EnsureWetComposeFbo(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (m_wetComposeFbo && m_wetComposeW == w && m_wetComposeH == h) return;
    if (!m_wetComposeFbo) glGenFramebuffers(1, &m_wetComposeFbo);
    if (!m_wetComposeTex) glGenTextures(1, &m_wetComposeTex);
    glBindTexture(GL_TEXTURE_2D, m_wetComposeTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_wetComposeFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_wetComposeTex, 0);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glBindTexture(GL_TEXTURE_2D, 0);
    m_wetComposeW = w;
    m_wetComposeH = h;
}

void LayerManager::ShutdownDocumentFbo() {
    if (m_wetComposeTex) { glDeleteTextures(1, &m_wetComposeTex);     m_wetComposeTex = 0; }
    if (m_wetComposeFbo) { glDeleteFramebuffers(1, &m_wetComposeFbo); m_wetComposeFbo = 0; }
    m_wetComposeW = m_wetComposeH = 0;
    if (m_docTex)      { glDeleteTextures(1, &m_docTex);         m_docTex = 0; }
    if (m_docFbo)      { glDeleteFramebuffers(1, &m_docFbo);     m_docFbo = 0; }
    if (m_blitVbo)     { glDeleteBuffers(1, &m_blitVbo);         m_blitVbo = 0; }
    if (m_blitVao)     { glDeleteVertexArrays(1, &m_blitVao);    m_blitVao = 0; }
    if (m_blitProgram) { glDeleteProgram(m_blitProgram);         m_blitProgram = 0; }
    m_docWidth = m_docHeight = 0;
    m_docFboValid = false;
}

void LayerManager::BlitDocumentFboToFrontBuffer(const float* surfaceTransformMatrix, unsigned int srcTex) {
    if (srcTex == 0) srcTex = m_docTex;
    if (!m_docFbo || !srcTex || !m_blitProgram) return;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND); // Opaque overwrite — zero glClear needed on front buffer!

    glUseProgram(m_blitProgram);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, srcTex);
    glUniform1i(m_locBlitTex, 0);

    if (m_locBlitTransform >= 0) {
        if (surfaceTransformMatrix != nullptr) {
            glUniformMatrix4fv(m_locBlitTransform, 1, GL_FALSE, surfaceTransformMatrix);
        } else {
            static const float kIdentity[16] = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f
            };
            glUniformMatrix4fv(m_locBlitTransform, 1, GL_FALSE, kIdentity);
        }
    }

    glBindVertexArray(m_blitVao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
}

void LayerManager::ApplyTransformedScissor(const ScreenRect& logicalRect, int vpWidth, int vpHeight, const float* surfaceTransformMatrix) {
    if (!logicalRect.valid || logicalRect.w <= 0 || logicalRect.h <= 0 || vpWidth <= 0 || vpHeight <= 0) {
        glDisable(GL_SCISSOR_TEST);
        return;
    }

    // Query physical bound viewport dimensions (in case hardware buffer rotated width/height)
    GLint physVp[4] = { 0, 0, vpWidth, vpHeight };
    glGetIntegerv(GL_VIEWPORT, physVp);
    const int physW = (physVp[2] > 0) ? physVp[2] : vpWidth;
    const int physH = (physVp[3] > 0) ? physVp[3] : vpHeight;

    Folio::Backends::LogicalRect lRect{ logicalRect.x, logicalRect.y, logicalRect.w, logicalRect.h, logicalRect.valid };
    const auto scissor = Folio::Backends::CalculatePhysicalScissor(
        lRect, vpWidth, vpHeight, surfaceTransformMatrix, physW, physH
    );

    if (scissor.enabled) {
        glEnable(GL_SCISSOR_TEST);
        glScissor(scissor.x, scissor.y, scissor.w, scissor.h);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
}

void LayerManager::RenderStateADocumentEngine(int vpWidth, int vpHeight, const float* surfaceTransformMatrix, bool isSdlHost) {
    if (vpWidth <= 0 || vpHeight <= 0) return;

    const auto startPass = std::chrono::steady_clock::now();
    if (m_lastRenderTimePoint.time_since_epoch().count() > 0) {
        const float dt = std::chrono::duration<float>(startPass - m_lastRenderTimePoint).count();
        if (dt >= 0.0005f && dt <= 0.25f) {
            const float instantFps = 1.0f / dt;
            m_telemetry.displayFps = (m_telemetry.displayFps <= 0.0f)
                ? instantFps
                : (m_telemetry.displayFps * 0.90f + instantFps * 0.10f);
            m_telemetry.frameLatencyMs = 1000.0f / m_telemetry.displayFps;
            m_lastDeltaTime = dt;
            m_animationTimeSec += dt;
        }
    }
    m_lastRenderTimePoint = startPass;

    EnsureDocumentFbo(vpWidth, vpHeight);

    GLint prevFbo = 0;
    GLint physVp[4] = { 0, 0, vpWidth, vpHeight };
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    glGetIntegerv(GL_VIEWPORT, physVp);

    glDisable(GL_SCISSOR_TEST);

    // 1. Render complete Document Canvas + Committed Strokes + Dear ImGui into offscreen m_docFbo (unrotated)
    glBindFramebuffer(GL_FRAMEBUFFER, m_docFbo);
    glViewport(0, 0, vpWidth, vpHeight);

    RenderDocumentCanvas(vpWidth, vpHeight, /*surfaceTransformMatrix=*/nullptr, /*renderStrokes=*/true);
    RenderImGui(vpWidth, vpHeight, /*surfaceTransformMatrix=*/nullptr, isSdlHost);

    m_docFboValid = true;
    m_wetUploadedModeledCount = 0;
    m_prevPredictionDirtyRect.valid = false;
    m_lastTelemetryHudUpdateSec = m_telemetry.timestampSec;

    // 2. Restore hardware front buffer (prevFbo) and present via single opaque textured quad pass (ZERO glClear!)
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glViewport(physVp[0], physVp[1], physVp[2], physVp[3]);
    glDisable(GL_SCISSOR_TEST);

    BlitDocumentFboToFrontBuffer(surfaceTransformMatrix);
    glFlush();

    const auto endPass = std::chrono::steady_clock::now();
    m_telemetry.passDurationMs = std::chrono::duration<float, std::milli>(endPass - startPass).count();
}

void LayerManager::RenderStateBWetScanout(int vpWidth, int vpHeight, const float* surfaceTransformMatrix) {
    if (!m_isStrokeActive || vpWidth <= 0 || vpHeight <= 0) return;

    const auto startPass = std::chrono::steady_clock::now();
    if (m_lastRenderTimePoint.time_since_epoch().count() > 0) {
        const float dt = std::chrono::duration<float>(startPass - m_lastRenderTimePoint).count();
        if (dt >= 0.0005f && dt <= 0.25f) {
            const float instantFps = 1.0f / dt;
            m_telemetry.displayFps = (m_telemetry.displayFps <= 0.0f)
                ? instantFps
                : (m_telemetry.displayFps * 0.90f + instantFps * 0.10f);
            m_telemetry.frameLatencyMs = 1000.0f / m_telemetry.displayFps;
            m_lastDeltaTime = dt;
            m_animationTimeSec += dt;
        }
    }
    m_lastRenderTimePoint = startPass;

    // If the offscreen Document FBO hasn't been baked yet (e.g. first frame of testbed), bake it once
    if (!m_docFboValid || m_docWidth != vpWidth || m_docHeight != vpHeight) {
        RenderStateADocumentEngine(vpWidth, vpHeight, surfaceTransformMatrix, /*isSdlHost=*/false);
    }

    EnsureGl();
    glViewport(0, 0, vpWidth, vpHeight);

    UpdateHoldToSnap();

    const auto& activePoints = m_liveEngine.GetLiveModeledPoints();
    const auto& predPoints   = m_liveEngine.GetPredictedPoints();
    const bool usePrediction = m_liveEngine.GetConfig().prediction.enable && (predPoints.size() > 1);

    // Build combined point stream (confirmed modeled + temporary Kalman predicted tail)
    std::vector<Folio::StrokePoint> combined(activePoints.begin(), activePoints.end());
    if (usePrediction) {
        combined.insert(combined.end(), predPoints.begin() + 1, predPoints.end());
    }

    if (combined.empty() && m_lastX > 0.0f) {
        const float wx = (m_lastX - m_canvasState.panX) / m_canvasState.Scale();
        const float wy = (m_lastY - m_canvasState.panY) / m_canvasState.Scale();
        combined.emplace_back(wx, wy, m_activeStyle.baseWidth * 0.5f, m_lastPressure);
    }

    if (combined.empty()) return;

    std::vector<Folio::CapsuleInstance> wetInstances;
    std::vector<uint32_t> wetEnds;
    std::vector<Folio::RasterDabInstance> wetDabs;
    if (m_useProRasterPipeline) {
        Folio::RasterDabBuilder::BuildDabInstances(
            combined, m_activeStyle.color, m_activeRasterBrush, wetDabs, m_canvasMaterial
        );
    } else if (!m_activeRecipe.empty()) {
        Folio::InkEngine::BuildBrushCapsules(
            combined, m_activeStyle.color, m_activeStyle.baseWidth,
            m_activeRecipe, NowStrokeClockSec(), wetInstances
        , 0.0, &wetEnds);
    } else if (m_activeStyle.pattern != Folio::StrokePattern::Solid) {
        Folio::InkEngine::BuildStrokeCapsules(combined, m_activeStyle.color, wetInstances, m_activeStyle.pattern,
                                              0.5 * m_activeStyle.baseWidth);
    }

    // Compute tight screen-space AABB around the newly added modeled segment + active prediction tail
    // The shapes tab overlays a fit of the whole stroke, so the whole stroke is repainted there
    const bool liveShape = m_inspectorGui.currentWorkspaceTab == 3;
    const size_t startIdx = (!liveShape && m_wetUploadedModeledCount > 2) ? (m_wetUploadedModeledCount - 2) : 0;
    float minSx =  1e9f, minSy =  1e9f;
    float maxSx = -1e9f, maxSy = -1e9f;

    for (size_t i = startIdx; i < combined.size(); ++i) {
        const float sx = static_cast<float>(combined[i].x) * m_canvasState.Scale() + m_canvasState.panX;
        const float sy = static_cast<float>(combined[i].y) * m_canvasState.Scale() + m_canvasState.panY;
        const float rPx = std::max(combined[i].r * m_canvasState.Scale(), m_activeStyle.baseWidth * m_canvasState.Scale()) + 12.0f;
        minSx = std::min(minSx, sx - rPx);
        minSy = std::min(minSy, sy - rPx);
        maxSx = std::max(maxSx, sx + rPx);
        maxSy = std::max(maxSy, sy + rPx);
    }

    if (!wetDabs.empty()) {
        for (const auto& dab : wetDabs) {
            float sx = dab.center.x * m_canvasState.Scale() + m_canvasState.panX;
            float sy = dab.center.y * m_canvasState.Scale() + m_canvasState.panY;
            float rPx = dab.radius * m_canvasState.Scale() + 8.0f;
            minSx = std::min(minSx, sx - rPx);
            minSy = std::min(minSy, sy - rPx);
            maxSx = std::max(maxSx, sx + rPx);
            maxSy = std::max(maxSy, sy + rPx);
        }
    } else if (!wetInstances.empty()) {
        for (const auto& inst : wetInstances) {
            float sx0 = inst.pointA.x * m_canvasState.Scale() + m_canvasState.panX;
            float sy0 = inst.pointA.y * m_canvasState.Scale() + m_canvasState.panY;
            float sx1 = inst.pointB.x * m_canvasState.Scale() + m_canvasState.panX;
            float sy1 = inst.pointB.y * m_canvasState.Scale() + m_canvasState.panY;
            float rPx = std::max(inst.radii.x, inst.radii.y) * m_canvasState.Scale() + 12.0f;
            minSx = std::min({minSx, sx0 - rPx, sx1 - rPx});
            minSy = std::min({minSy, sy0 - rPx, sy1 - rPx});
            maxSx = std::max({maxSx, sx0 + rPx, sx1 + rPx});
            maxSy = std::max({maxSy, sy0 + rPx, sy1 + rPx});
        }
    }

    // Also include the latest raw input sample in the dirty rect so red crosshairs/raw polyline are never clipped
    if (!m_lastRawSamples.empty()) {
        const auto& lastRaw = m_lastRawSamples.back();
        const float rsx = static_cast<float>(lastRaw.x) * m_canvasState.Scale() + m_canvasState.panX;
        const float rsy = static_cast<float>(lastRaw.y) * m_canvasState.Scale() + m_canvasState.panY;
        minSx = std::min(minSx, rsx - 16.0f);
        minSy = std::min(minSy, rsy - 16.0f);
        maxSx = std::max(maxSx, rsx + 16.0f);
        maxSy = std::max(maxSy, rsy + 16.0f);
    }

    if (liveShape) {
        for (const auto& p : Folio::InkEngine::RecognizeShape(activePoints, m_liveEngine.GetConfig()).syntheticPoints) {
            const float sx = static_cast<float>(p.x) * m_canvasState.Scale() + m_canvasState.panX;
            const float sy = static_cast<float>(p.y) * m_canvasState.Scale() + m_canvasState.panY;
            minSx = std::min(minSx, sx - 12.0f);
            minSy = std::min(minSy, sy - 12.0f);
            maxSx = std::max(maxSx, sx + 12.0f);
            maxSy = std::max(maxSy, sy + 12.0f);
        }
    }

    if (int bx = 0, by = 0, bw = 0, bh = 0; HoldBarRect(bx, by, bw, bh)) {
        minSx = std::min(minSx, static_cast<float>(bx));
        minSy = std::min(minSy, static_cast<float>(by));
        maxSx = std::max(maxSx, static_cast<float>(bx + bw));
        maxSy = std::max(maxSy, static_cast<float>(by + bh));
    }

    ScreenRect currentTipRect{};
    if (maxSx > minSx && maxSy > minSy) {
        currentTipRect.x = std::clamp(static_cast<int>(std::floor(minSx)), 0, vpWidth);
        currentTipRect.y = std::clamp(static_cast<int>(std::floor(minSy)), 0, vpHeight);
        int x1 = std::clamp(static_cast<int>(std::ceil(maxSx)), 0, vpWidth);
        int y1 = std::clamp(static_cast<int>(std::ceil(maxSy)), 0, vpHeight);
        currentTipRect.w = std::max(0, x1 - currentTipRect.x);
        currentTipRect.h = std::max(0, y1 - currentTipRect.y);
        currentTipRect.valid = (currentTipRect.w > 0 && currentTipRect.h > 0);
    }

    // Union previous frame's prediction tail AABB with current tip AABB
    ScreenRect unionRect = currentTipRect;
    if (m_prevPredictionDirtyRect.valid && unionRect.valid) {
        int ux0 = std::min(unionRect.x, m_prevPredictionDirtyRect.x);
        int uy0 = std::min(unionRect.y, m_prevPredictionDirtyRect.y);
        int ux1 = std::max(unionRect.x + unionRect.w, m_prevPredictionDirtyRect.x + m_prevPredictionDirtyRect.w);
        int uy1 = std::max(unionRect.y + unionRect.h, m_prevPredictionDirtyRect.y + m_prevPredictionDirtyRect.h);
        unionRect.x = ux0;
        unionRect.y = uy0;
        unionRect.w = ux1 - ux0;
        unionRect.h = uy1 - uy0;
        unionRect.valid = (unionRect.w > 0 && unionRect.h > 0);
    } else if (m_prevPredictionDirtyRect.valid) {
        unionRect = m_prevPredictionDirtyRect;
    }

    if (m_snapRepaint) {
        unionRect = { 0, 0, vpWidth, vpHeight, true };
        m_snapRepaint = false;
    }

    m_prevPredictionDirtyRect = currentTipRect;
    if (activePoints.size() > 1) {
        m_wetUploadedModeledCount = activePoints.size() - 1;
    }

    const bool isModeler = (m_inspectorGui.currentWorkspaceTab == 0);
    const bool drawStroke = !isModeler || m_inspectorGui.showSolidMeshInModeler;
    const bool diagTab = (m_inspectorGui.currentWorkspaceTab == 0 || m_inspectorGui.currentWorkspaceTab == 1 || liveShape);
    // The tip (ink and diagnostics) is composed off-screen and presented in ONE opaque scissored blit,
    // so the scan-out never sees an erased-but-not-yet-redrawn rectangle (no flicker / smear).
    const bool atomicCompose = unionRect.valid && m_docFbo != 0;

    Folio::Backends::CanvasTransform transform(m_canvasState.panX, m_canvasState.panY, m_canvasState.Scale());
    auto drawWet = [&](const float* mat) {
        if (!drawStroke) return;
        if (m_useProRasterPipeline) {
            m_rasterDabRenderer.UploadDabs(wetDabs);
            m_rasterDabRenderer.Render(transform, vpWidth, vpHeight, m_activeRasterBrush, m_canvasMaterial, mat);
        } else if (!wetInstances.empty()) {
            m_capsuleRenderer.RenderCoats(wetInstances, wetEnds,
                transform, vpWidth, vpHeight, m_activeBrush, /*singlePassWet=*/!m_activeBrush.unionOverlap, mat, m_activeRecipe.coats);
        } else {
            m_capsuleRenderer.RenderStroke(
                combined, Folio::InkEngine::PackGpuColor(m_activeStyle.color), transform,
                vpWidth, vpHeight, m_activeBrush, /*singlePassWet=*/!m_activeBrush.unionOverlap, mat);
        }
    };

    // Diagnostic tabs (Workspace 0 & 1) add live splines, crosshairs & prediction trail over the tip
    auto drawOverlay = [&](const float* mat) {
        DrawHoldBar(vpWidth, vpHeight, mat);
        if (!diagTab || !unionRect.valid) return;
        EnsureImGui(vpWidth, vpHeight, false);
        ImGui_ImplOpenGL3_SetSurfaceTransform(mat);
        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();
        RenderDiagnosticsOverlay(m_inspectorGui, *this, vpWidth, vpHeight);
        ImGui::Render();
        ApplyTransformedScissor(unionRect, vpWidth, vpHeight, mat);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    };

    if (atomicCompose) {
        GLint prevFbo = 0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
        EnsureWetComposeFbo(vpWidth, vpHeight);

        glBindFramebuffer(GL_FRAMEBUFFER, m_wetComposeFbo);
        glViewport(0, 0, vpWidth, vpHeight);
        ApplyTransformedScissor(unionRect, vpWidth, vpHeight, nullptr);
        BlitDocumentFboToFrontBuffer(nullptr);
        drawWet(nullptr);
        drawOverlay(nullptr);

        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
        glViewport(0, 0, vpWidth, vpHeight);
        ApplyTransformedScissor(unionRect, vpWidth, vpHeight, surfaceTransformMatrix);
        BlitDocumentFboToFrontBuffer(surfaceTransformMatrix, m_wetComposeTex);
    } else {
        // 1. Apply tight hardware scissor around the dirty pen tip & prediction region
        if (unionRect.valid) {
            ApplyTransformedScissor(unionRect, vpWidth, vpHeight, surfaceTransformMatrix);
            BlitDocumentFboToFrontBuffer(surfaceTransformMatrix);
        } else {
            glDisable(GL_SCISSOR_TEST);
        }
        // 2. Render wet stroke capsules inside the scissored dirty box
        drawWet(surfaceTransformMatrix);
        drawOverlay(surfaceTransformMatrix);
    }

    // 4. Throttled (~15 Hz) live refresh of the inspector panels. They are redrawn into the document
    // buffer, so later tip blits show the new panel too, then copied to the screen window by window.
    if ((m_telemetry.timestampSec - m_lastTelemetryHudUpdateSec) >= 0.066 || m_lastTelemetryHudUpdateSec <= 0.0) {
        m_lastTelemetryHudUpdateSec = m_telemetry.timestampSec;
        RefreshPanels(vpWidth, vpHeight, surfaceTransformMatrix);
    }

    glDisable(GL_SCISSOR_TEST);
    glFlush();

    const auto endPass = std::chrono::steady_clock::now();
    m_telemetry.passDurationMs = std::chrono::duration<float, std::milli>(endPass - startPass).count();
}

void LayerManager::ReplayRawStroke() {
    if (m_lastRawSamples.empty()) return;

    m_liveEngine.BeginStroke(
        m_lastRawSamples[0].x, m_lastRawSamples[0].y,
        m_lastRawSamples[0].pressure, m_lastRawSamples[0].timestampSec,
        m_activeStyle, m_canvasState.zoom,
        m_lastRawSamples[0].tiltX, m_lastRawSamples[0].tiltY
    );
    for (size_t i = 1; i < m_lastRawSamples.size(); ++i) {
        m_liveEngine.AppendPoint(
            m_lastRawSamples[i].x, m_lastRawSamples[i].y,
            m_lastRawSamples[i].pressure, m_lastRawSamples[i].timestampSec,
            m_lastRawSamples[i].tiltX, m_lastRawSamples[i].tiltY
        );
    }
    Folio::FinishedStrokeData fin = m_liveEngine.FinishStroke();
    m_lastRawModeledPoints = std::move(fin.rawModeledPoints);
    m_lastFinishedPoints   = std::move(fin.modeledPoints);
    m_graphRawSamples      = m_lastRawSamples;
    if (!m_documentStrokes.empty() && !m_lastFinishedPoints.empty()) {
        auto& st = m_documentStrokes.back();
        st.points = m_lastFinishedPoints;
        st.brush = m_activeBrush;
        st.color = Folio::InkEngine::PackGpuColor(m_activeStyle.color);
        st.recipe = m_activeRecipe;
        st.baseWidth = m_activeStyle.baseWidth;
        if (m_useProRasterPipeline) {
            st.isRasterStroke = true;
            st.rasterBrush = m_activeRasterBrush;
            st.customInstances.clear();
            Folio::RasterDabBuilder::BuildDabInstances(
                st.points, m_activeStyle.color, st.rasterBrush, st.rasterDabs, m_canvasMaterial
            );
        } else if (!m_activeRecipe.empty()) {
            st.isRasterStroke = false;
            st.rasterDabs.clear();
            Folio::InkEngine::BuildBrushCapsules(
                st.points, m_activeStyle.color, m_activeStyle.baseWidth,
                m_activeRecipe, NowStrokeClockSec(), st.customInstances
            , 0.0, &st.coatEnds);
        } else {
            st.isRasterStroke = false;
            st.rasterDabs.clear();
            st.customInstances.clear();
        }
    } else if (!m_lastFinishedPoints.empty()) {
        DocumentStroke stroke;
        stroke.points = m_lastFinishedPoints;
        stroke.brush = m_activeBrush;
        stroke.color = Folio::InkEngine::PackGpuColor(m_activeStyle.color);
        stroke.recipe = m_activeRecipe;
        stroke.baseWidth = m_activeStyle.baseWidth;
        if (m_useProRasterPipeline) {
            stroke.isRasterStroke = true;
            stroke.rasterBrush = m_activeRasterBrush;
            Folio::RasterDabBuilder::BuildDabInstances(
                stroke.points, m_activeStyle.color, stroke.rasterBrush, stroke.rasterDabs, m_canvasMaterial
            );
        } else if (!m_activeRecipe.empty()) {
            Folio::InkEngine::BuildBrushCapsules(
                stroke.points, m_activeStyle.color, m_activeStyle.baseWidth,
                m_activeRecipe, NowStrokeClockSec(), stroke.customInstances
            , 0.0, &stroke.coatEnds);
        }
        m_documentStrokes.push_back(std::move(stroke));
    }
    m_snowSceneDirty = true;
    if (onDocumentDirty) {
        onDocumentDirty();
    }
}

Folio::Point2D LayerManager::VisibleCanvasCenter() const noexcept {
    // The panels sit on the right, so aim left of the middle
    return { (0.35f * static_cast<float>(m_viewWidth) - m_canvasState.panX) / m_canvasState.Scale(),
             (0.55f * static_cast<float>(m_viewHeight) - m_canvasState.panY) / m_canvasState.Scale() };
}

namespace {

bool InFill(const DocumentStroke& stroke, Folio::Point2D p) {
    if (!Folio::PointInFill(stroke.fillLoop, p)) return false;
    for (const auto& hole : stroke.fillHoles) {
        if (Folio::PointInFill(hole, p)) return false;
    }
    return true;
}

} // namespace

void LayerManager::FillAt(double worldX, double worldY) {
    const Folio::Point2D at{ worldX, worldY };
    const Folio::InfillStyle style = m_inspectorGui.FillStyle();
    auto& status = m_inspectorGui.fillStatus;
    const auto changed = [&] {
        m_docFboValid = false;
        m_snowSceneDirty = true;
        if (onDocumentDirty) onDocumentDirty();
    };

    // Tapping a fill again restyles it, or removes it when the style is the same
    for (size_t i = m_documentStrokes.size(); i-- > 0;) {
        auto& stroke = m_documentStrokes[i];
        if (!stroke.isFillObject || !InFill(stroke, at)) continue;
        if (stroke.fill == style) {
            m_documentStrokes.erase(m_documentStrokes.begin() + static_cast<std::ptrdiff_t>(i));
            status = "Fill removed";
        } else {
            stroke.fill = style;
            stroke.fillScale = 0.0f;
            status = "Fill restyled";
        }
        m_addedShapeIndex = SIZE_MAX;
        changed();
        return;
    }

    std::vector<Folio::FillBarrier> barriers;
    for (auto& stroke : m_documentStrokes) {
        if (stroke.isFillObject || stroke.recipe.emitsSnow) continue;
        if (stroke.id == 0) stroke.id = m_nextStrokeId++;
        const size_t before = barriers.size();
        if (!stroke.customInstances.empty()) {
            for (const auto& c : stroke.customInstances) {
                barriers.push_back({ { c.pointA.x, c.pointA.y }, { c.pointB.x, c.pointB.y },
                                     std::max(c.radii.x, c.radii.y), stroke.id });
            }
        } else if (!stroke.hideOutline) {
            for (size_t i = 1; i < stroke.points.size(); ++i) {
                const auto &a = stroke.points[i - 1], &b = stroke.points[i];
                barriers.push_back({ { a.x, a.y }, { b.x, b.y }, b.r, stroke.id });
            }
        }
        if (barriers.size() == before) { // a shape that is only a fill
            for (size_t i = 0; i < stroke.fillLoop.size(); ++i) {
                barriers.push_back({ stroke.fillLoop[i], stroke.fillLoop[(i + 1) % stroke.fillLoop.size()], 0.0, stroke.id });
            }
        }
    }

    Folio::RegionFillSettings settings;
    settings.gapMm = m_inspectorGui.fillGapMm;
    settings.maxAreaMm2 = 100.0 * m_inspectorGui.fillMaxAreaCm2;
    Folio::FillRegion region = Folio::FindFillRegion(barriers, at, settings);
    switch (region.status) {
        case Folio::RegionStatus::Unbounded: status = "Not filled: that area is open"; return;
        case Folio::RegionStatus::TooBig:    status = "Not filled: area is over the size limit"; return;
        case Folio::RegionStatus::TooSmall:  status = "Not filled: area is too small"; return;
        case Folio::RegionStatus::OnInk:     status = "Not filled: tap inside, not on a line"; return;
        case Folio::RegionStatus::Ok:        break;
    }

    const Folio::ShapeDefinition shape = Folio::ShapeFromRegion(region);
    DocumentStroke object;
    object.isFillObject = object.hideOutline = true;
    object.id = m_nextStrokeId++;
    object.fillLoop = Folio::BuildOutline(shape);
    object.fillHoles = Folio::BuildHoles(shape);
    object.fill = style;
    object.borderIds = region.sources;

    // Under all ink, over earlier fills
    size_t index = 0;
    while (index < m_documentStrokes.size() && m_documentStrokes[index].isFillObject) ++index;
    m_documentStrokes.insert(m_documentStrokes.begin() + static_cast<std::ptrdiff_t>(index), std::move(object));
    m_addedShapeIndex = SIZE_MAX;

    char text[64];
    std::snprintf(text, sizeof(text), "Filled %.1f cm2, %zu border stroke(s)", region.areaMm2 / 100.0, region.sources.size());
    status = text;
    m_spreadId = m_documentStrokes[index].id;
    m_spread = std::move(region);
    m_spreadStartSec = SteadySec();
    changed();
}

void LayerManager::BeginMove(double worldX, double worldY) {
    m_moving.clear();
    m_moveFrom = { worldX, worldY };
    size_t picked = SIZE_MAX;
    // Ink lies over fills, so look for a stroke first
    for (size_t i = m_documentStrokes.size(); i-- > 0 && picked == SIZE_MAX;) {
        const auto& stroke = m_documentStrokes[i];
        if (stroke.isFillObject) continue;
        for (const auto& p : stroke.points) {
            if (std::hypot(p.x - worldX, p.y - worldY) <= p.r + 2.0) { picked = i; break; }
        }
    }
    for (size_t i = m_documentStrokes.size(); i-- > 0 && picked == SIZE_MAX;) {
        const auto& stroke = m_documentStrokes[i];
        if (!stroke.fillLoop.empty() && InFill(stroke, m_moveFrom)) picked = i;
    }
    if (picked == SIZE_MAX) return;

    m_moving.push_back(picked);
    if (!m_inspectorGui.lockFills) return;
    // Everything joined to it through a fill comes along
    for (size_t head = 0; head < m_moving.size(); ++head) {
        const auto& from = m_documentStrokes[m_moving[head]];
        for (size_t i = 0; i < m_documentStrokes.size(); ++i) {
            const auto& other = m_documentStrokes[i];
            const auto borders = [](const DocumentStroke& fill, const DocumentStroke& ink) {
                return ink.id != 0 && std::find(fill.borderIds.begin(), fill.borderIds.end(), ink.id) != fill.borderIds.end();
            };
            if ((borders(from, other) || borders(other, from)) &&
                std::find(m_moving.begin(), m_moving.end(), i) == m_moving.end()) {
                m_moving.push_back(i);
            }
        }
    }
}

void LayerManager::ContinueMove(double worldX, double worldY) {
    const double dx = worldX - m_moveFrom.x, dy = worldY - m_moveFrom.y;
    m_moveFrom = { worldX, worldY };
    const auto shift = [dx, dy](auto& points) {
        for (auto& p : points) { p.x += dx; p.y += dy; }
    };
    for (const size_t i : m_moving) {
        auto& stroke = m_documentStrokes[i];
        shift(stroke.points);
        shift(stroke.fillLoop);
        for (auto& hole : stroke.fillHoles) shift(hole);
        for (auto& c : stroke.customInstances) {
            c.pointA.x += static_cast<float>(dx);
            c.pointA.y += static_cast<float>(dy);
            c.pointB.x += static_cast<float>(dx);
            c.pointB.y += static_cast<float>(dy);
        }
        stroke.fillScale = 0.0f;
    }
    m_spreadId = 0;
    m_addedShapeIndex = SIZE_MAX;
    m_docFboValid = false;
    m_snowSceneDirty = true;
    if (onDocumentDirty) onDocumentDirty();
}

void LayerManager::AddShape(const Folio::ShapeDefinition& shape, bool filled, bool outlined) {
    m_addedShapeIndex = m_documentStrokes.size();
    m_documentStrokes.emplace_back();
    UpdateAddedShape(shape, filled, outlined);
}

void LayerManager::UpdateAddedShape(const Folio::ShapeDefinition& shape, bool filled, bool outlined) {
    if (m_addedShapeIndex >= m_documentStrokes.size()) return;
    DocumentStroke& stroke = m_documentStrokes[m_addedShapeIndex];
    stroke.points = Folio::BuildShapeStroke(shape, m_activeStyle.baseWidth * 0.5f);
    stroke.color = Folio::InkEngine::PackGpuColor(m_activeStyle.color);
    stroke.brush = m_activeBrush;
    stroke.hideOutline = !outlined && filled && shape.IsClosed();
    stroke.fillLoop = filled && shape.IsClosed() ? Folio::BuildOutline(shape) : std::vector<Folio::Point2D>{};
    stroke.fill = m_inspectorGui.FillStyle();
    stroke.pattern = m_activeStyle.pattern;
    stroke.fillScale = 0.0f;
    m_docFboValid = false;
    m_snowSceneDirty = true;
    if (onDocumentDirty) onDocumentDirty();
}

void LayerManager::SetLastFinishedPoints(std::vector<Folio::StrokePoint> points) {
    m_lastFinishedPoints = std::move(points);
    m_lastWasSnapped = false;
    if (!m_documentStrokes.empty() && !m_lastFinishedPoints.empty()) {
        auto& st = m_documentStrokes.back();
        st.points = m_lastFinishedPoints;
        st.brush = m_activeBrush;
        st.color = Folio::InkEngine::PackGpuColor(m_activeStyle.color);
        st.recipe = m_activeRecipe;
        st.baseWidth = m_activeStyle.baseWidth;
        if (m_useProRasterPipeline) {
            st.isRasterStroke = true;
            st.rasterBrush = m_activeRasterBrush;
            st.customInstances.clear();
            Folio::RasterDabBuilder::BuildDabInstances(
                st.points, m_activeStyle.color, st.rasterBrush, st.rasterDabs, m_canvasMaterial
            );
        } else if (!m_activeRecipe.empty()) {
            st.isRasterStroke = false;
            st.rasterDabs.clear();
            Folio::InkEngine::BuildBrushCapsules(
                st.points, m_activeStyle.color, m_activeStyle.baseWidth,
                m_activeRecipe, NowStrokeClockSec(), st.customInstances
            , 0.0, &st.coatEnds);
        } else {
            st.isRasterStroke = false;
            st.rasterDabs.clear();
            st.customInstances.clear();
        }
    } else if (!m_lastFinishedPoints.empty()) {
        DocumentStroke stroke;
        stroke.points = m_lastFinishedPoints;
        stroke.brush = m_activeBrush;
        stroke.color = Folio::InkEngine::PackGpuColor(m_activeStyle.color);
        stroke.recipe = m_activeRecipe;
        stroke.baseWidth = m_activeStyle.baseWidth;
        if (m_useProRasterPipeline) {
            stroke.isRasterStroke = true;
            stroke.rasterBrush = m_activeRasterBrush;
            Folio::RasterDabBuilder::BuildDabInstances(
                stroke.points, m_activeStyle.color, stroke.rasterBrush, stroke.rasterDabs, m_canvasMaterial
            );
        } else if (!m_activeRecipe.empty()) {
            Folio::InkEngine::BuildBrushCapsules(
                stroke.points, m_activeStyle.color, m_activeStyle.baseWidth,
                m_activeRecipe, NowStrokeClockSec(), stroke.customInstances
            , 0.0, &stroke.coatEnds);
        }
        m_documentStrokes.push_back(std::move(stroke));
    }
    m_snowSceneDirty = true;
    if (onDocumentDirty) {
        onDocumentDirty();
    }
}

void LayerManager::InjectTestScribble() {
    Folio::V2::InjectTestScribble(*this);
}

void LayerManager::LoadRepro114() {
    Folio::V2::LoadRepro114(*this);
}

void LayerManager::AddDocumentStroke(DocumentStroke stroke) {
    if (m_isTestbedMode) {
        m_documentStrokes.clear();
            m_addedShapeIndex = SIZE_MAX;
    }
    m_documentStrokes.push_back(std::move(stroke));
    m_docFboValid = false;
    m_snowSceneDirty = true;
    if (onDocumentDirty) {
        onDocumentDirty();
    }
}

void LayerManager::ClearDocument() {
    m_liveEngine.CancelStroke();
    m_documentStrokes.clear();
    m_addedShapeIndex = SIZE_MAX;
    // The diagnostic overlays draw the last stroke from these
    m_lastRawSamples.clear();
    m_graphRawSamples.clear();
    m_lastRawModeledPoints.clear();
    m_lastFinishedPoints.clear();
    m_lastWasSnapped = false;
    m_snow.Clear();
    m_spreadId = 0;
    m_moving.clear();
    m_inspectorGui.fillStatus.clear();
    m_snowSceneDirty = true;
    m_isStrokeActive = false;
    m_docFboValid = false;

    if (onDocumentDirty) {
        onDocumentDirty();
    }
}

void LayerManager::RebuildDocumentCustomInstances() {
    if (m_documentStrokes.empty()) return;
    if (m_useProRasterPipeline) {
        m_documentStrokes.back().rasterBrush = m_activeRasterBrush;
        for (auto& st : m_documentStrokes) {
            if (st.isRasterStroke && !st.points.empty()) {
                Folio::RasterDabBuilder::BuildDabInstances(
                    st.points,
                    Folio::ColorRgba(
                        static_cast<uint8_t>(st.color & 0xFF),
                        static_cast<uint8_t>((st.color >> 8) & 0xFF),
                        static_cast<uint8_t>((st.color >> 16) & 0xFF),
                        255),
                    st.rasterBrush, st.rasterDabs, m_canvasMaterial
                );
            }
        }
    } else {
        auto& stroke = m_documentStrokes.back();
        // Tuning a brush updates the stroke drawn with it; picking another brush leaves kept strokes alone
        if (!m_isTestbedMode && stroke.recipe.name != m_activeRecipe.name) return;
        m_snowSceneDirty = true;
        stroke.color = Folio::InkEngine::PackGpuColor(m_activeStyle.color);
        stroke.recipe = m_activeRecipe;
        stroke.baseWidth = m_activeStyle.baseWidth;
        if (!m_activeRecipe.empty() && !stroke.points.empty()) {
            Folio::InkEngine::BuildBrushCapsules(
                stroke.points, m_activeStyle.color, m_activeStyle.baseWidth,
                m_activeRecipe, NowStrokeClockSec(), stroke.customInstances
            , 0.0, &stroke.coatEnds);
        } else {
            stroke.customInstances.clear();
        }
    }
    m_docFboValid = false;
    if (onDocumentDirty) {
        onDocumentDirty();
    }
}

} // namespace Folio::V2
