/**
 * =========================================================================================
 * @file folio_backends/sdl_gpu/sdl_gpu_presenter.cpp
 * @brief SDL3 GPU (Vulkan / D3D12 / Metal) Low-Latency Surface Presenter & Capsule Renderer
 * =========================================================================================
 */

#include "folio_backends/sdl_gpu/sdl_gpu_presenter.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#include <algorithm>
#include <cstring>
#include <iostream>
#include <vector>

namespace Folio::Backends {

SdlGpuPresenter::~SdlGpuPresenter() {
    Shutdown();
}

bool SdlGpuPresenter::Init(void* sdlWindow) {
    return InitWithDevice(static_cast<SDL_Window*>(sdlWindow), nullptr);
}

bool SdlGpuPresenter::InitWithDevice(SDL_Window* sdlWindow, SDL_GPUDevice* externalDevice) {
    Shutdown();

    m_window = sdlWindow;
    if (!m_window) return false;

    if (externalDevice) {
        m_device = externalDevice;
        m_ownsDevice = false;
    } else {
        m_device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL |
                                           SDL_GPU_SHADERFORMAT_MSL, false, nullptr);
        m_ownsDevice = true;
        if (!m_device) {
            std::cerr << "[SdlGpuPresenter] SDL_CreateGPUDevice failed: " << SDL_GetError() << std::endl;
            return false;
        }
        if (!SDL_ClaimWindowForGPUDevice(m_device, m_window)) {
            std::cerr << "[SdlGpuPresenter] SDL_ClaimWindowForGPUDevice failed: " << SDL_GetError() << std::endl;
            Shutdown();
            return false;
        }
    }

    SDL_GetWindowSizeInPixels(m_window, &m_width, &m_height);
    SetPresentModeLowLatency(true);

    if (!m_renderer.Init(m_device, SDL_GetGPUSwapchainTextureFormat(m_device, m_window))) {
        Shutdown();
        return false;
    }

    m_initialized = true;
    return true;
}

void SdlGpuPresenter::Shutdown() {
    if (m_device) {
        SDL_WaitForGPUIdle(m_device);
        DestroyDocTexture();
        m_renderer.Shutdown();
        if (m_ownsDevice) {
            if (m_window) {
                SDL_ReleaseWindowFromGPUDevice(m_device, m_window);
            }
            SDL_DestroyGPUDevice(m_device);
        }
        m_device = nullptr;
    }
    m_window = nullptr;
    m_ownsDevice = true;
    m_width = 0;
    m_height = 0;
    m_initialized = false;
    m_wasLiveInking = false;
}

bool SdlGpuPresenter::EnsureDocTexture(int width, int height) {
    if (!m_device || !m_window || width <= 0 || height <= 0) return false;
    if (m_docTex && m_docW == width && m_docH == height) return true;

    DestroyDocTexture();

    SDL_GPUTextureCreateInfo tInfo{};
    tInfo.type = SDL_GPU_TEXTURETYPE_2D;
    tInfo.format = SDL_GetGPUSwapchainTextureFormat(m_device, m_window);
    tInfo.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    tInfo.width = static_cast<Uint32>(width);
    tInfo.height = static_cast<Uint32>(height);
    tInfo.layer_count_or_depth = 1;
    tInfo.num_levels = 1;

    m_docTex = SDL_CreateGPUTexture(m_device, &tInfo);
    if (!m_docTex) return false;

    m_docW = width;
    m_docH = height;
    m_docTexValid = false;
    return true;
}

void SdlGpuPresenter::DestroyDocTexture() {
    if (m_device && m_docTex) {
        SDL_ReleaseGPUTexture(m_device, m_docTex);
        m_docTex = nullptr;
    }
    m_docW = 0;
    m_docH = 0;
    m_docTexValid = false;
}

bool SdlGpuPresenter::NeedsDocRefresh(bool docDirty,
                                      bool uiDirty,
                                      bool hasActiveVideo,
                                      bool isLiveInking,
                                      double refreshIntervalMs) const {
    if (!m_docTexValid || m_docW != m_width || m_docH != m_height) {
        return true;
    }
    if (!docDirty && !uiDirty && !hasActiveVideo) {
        return false;
    }
    if (!isLiveInking) {
        return true;
    }
    const auto now = std::chrono::steady_clock::now();
    const double elapsedMs = std::chrono::duration<double, std::milli>(now - m_lastDocRenderTime).count();
    return elapsedMs >= refreshIntervalMs;
}

bool SdlGpuPresenter::BeginDocPass(SDL_GPUCommandBuffer* /*cmd*/, int* outWidth, int* outHeight) {
    if (!m_initialized || !m_window) return false;
    SDL_GetWindowSizeInPixels(m_window, &m_width, &m_height);
    if (!EnsureDocTexture(m_width, m_height)) return false;
    if (outWidth) *outWidth = m_width;
    if (outHeight) *outHeight = m_height;
    return true;
}

void SdlGpuPresenter::EndDocPass() {
    m_lastDocRenderTime = std::chrono::steady_clock::now();
    m_docTexValid = true;
}

void SdlGpuPresenter::BlitDocToScreen(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* swapTex, uint32_t swW, uint32_t swH) {
    if (!cmd || !swapTex || !m_docTex || m_docW <= 0 || m_docH <= 0) return;

    SDL_GPUBlitInfo blit{};
    blit.source.texture = m_docTex;
    blit.source.w = static_cast<Uint32>(m_docW);
    blit.source.h = static_cast<Uint32>(m_docH);
    blit.destination.texture = swapTex;
    blit.destination.w = swW;
    blit.destination.h = swH;
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_NEAREST;
    SDL_BlitGPUTexture(cmd, &blit);
}

bool SdlGpuPresenter::RenderWetOverlay(SDL_GPUCommandBuffer* cmd,
                                       SDL_GPUTexture* targetTex,
                                       uint32_t targetW,
                                       uint32_t targetH,
                                       std::span<const CapsuleInstance> wetInstances,
                                       const CanvasTransform& transform,
                                       float grainStrength,
                                       float grainDensity,
                                       int scissorX,
                                       int scissorY,
                                       int scissorW,
                                       int scissorH) {
    if (!m_initialized || !cmd || !targetTex) return false;
    if (wetInstances.empty() || targetW == 0 || targetH == 0) return true;

    InkBatch wet{};
    wet.capsules = wetInstances;
    wet.brush.grain = grainStrength;
    wet.brush.grainScale = grainDensity;
    wet.singlePassWet = true;

    SDL_Rect clip{};
    if (scissorW > 0 && scissorH > 0) {
        const int maxW = static_cast<int>(targetW);
        const int maxH = static_cast<int>(targetH);
        clip.x = std::clamp(scissorX, 0, maxW);
        clip.y = std::clamp(scissorY, 0, maxH);
        clip.w = std::clamp(scissorW - (clip.x - scissorX), 0, maxW - clip.x);
        clip.h = std::clamp(scissorH - (clip.y - scissorY), 0, maxH - clip.y);
    }
    return m_renderer.Render(cmd, targetTex, targetW, targetH, transform, std::span(&wet, 1), nullptr,
                             clip.w > 0 && clip.h > 0 ? &clip : nullptr);
}

bool SdlGpuPresenter::RenderBatches(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, uint32_t width,
                                    uint32_t height, const CanvasTransform& transform,
                                    std::span<const InkBatch> batches, const SDL_FColor* clear) {
    return m_initialized && m_renderer.Render(cmd, target, width, height, transform, batches, clear);
}

bool SdlGpuPresenter::SetPresentModeLowLatency(bool enableLowLatency) {
    if (!m_device || !m_window) return false;
    SDL_GPUPresentMode mode = SDL_GPU_PRESENTMODE_VSYNC;
    if (enableLowLatency) {
        if (SDL_WindowSupportsGPUPresentMode(m_device, m_window, SDL_GPU_PRESENTMODE_MAILBOX)) {
            mode = SDL_GPU_PRESENTMODE_MAILBOX;
            m_activePresentMode = 2;
        } else if (SDL_WindowSupportsGPUPresentMode(m_device, m_window, SDL_GPU_PRESENTMODE_IMMEDIATE)) {
            mode = SDL_GPU_PRESENTMODE_IMMEDIATE;
            m_activePresentMode = 1;
        } else {
            m_activePresentMode = 0;
        }
    } else {
        m_activePresentMode = 0;
    }
    return SDL_SetGPUSwapchainParameters(
        m_device, m_window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode);
}

void SdlGpuPresenter::SetLiveInkingState(bool isLiveInking) {
    if (isLiveInking != m_wasLiveInking) {
        SetPresentModeLowLatency(isLiveInking);
        m_wasLiveInking = isLiveInking;
    }
}

bool SdlGpuPresenter::BeginWetDraw(int* outWidth, int* outHeight) {
    if (!m_initialized || !m_window) return false;
    SDL_GetWindowSizeInPixels(m_window, &m_width, &m_height);
    if (outWidth) *outWidth = m_width;
    if (outHeight) *outHeight = m_height;
    return true;
}

void SdlGpuPresenter::EndWetDraw() const {}

void SdlGpuPresenter::Clear(float, float, float, float) {}

bool SdlGpuPresenter::RenderFrame(std::span<const CapsuleInstance> committedInstances,
                                  std::span<const CapsuleInstance> wetInstances,
                                  const CanvasTransform& transform,
                                  float grainStrength,
                                  float grainDensity,
                                  float* outEngineDrawMs,
                                  float* outSwapWaitMs) {
    if (!m_initialized) return false;

    const auto tStart = std::chrono::steady_clock::now();
    SDL_GetWindowSizeInPixels(m_window, &m_width, &m_height);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(m_device);
    if (!cmd) return false;

    SDL_GPUTexture* swapTex = nullptr;
    Uint32 swW = 0, swH = 0;
    const auto tBeforeSwap = std::chrono::steady_clock::now();
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(cmd, m_window, &swapTex, &swW, &swH)) {
        SDL_CancelGPUCommandBuffer(cmd);
        return false;
    }
    const auto tAfterAcquire = std::chrono::steady_clock::now();

    if (swapTex) {
        InkBatch committed{};
        committed.capsules = committedInstances;
        committed.brush.grain = grainStrength;
        committed.brush.grainScale = grainDensity;
        InkBatch wet = committed;
        wet.capsules = wetInstances;
        wet.singlePassWet = true;
        const InkBatch batches[] = { committed, wet };
        const SDL_FColor page{ 0.11f, 0.12f, 0.14f, 1.0f };
        m_renderer.Render(cmd, swapTex, swW, swH, transform, batches, &page);
    }

    const auto tBeforeSubmit = std::chrono::steady_clock::now();
    SDL_SubmitGPUCommandBuffer(cmd);
    const auto tEnd = std::chrono::steady_clock::now();

    if (outEngineDrawMs) {
        *outEngineDrawMs = std::chrono::duration<float, std::milli>(tBeforeSwap - tStart).count()
                         + std::chrono::duration<float, std::milli>(tBeforeSubmit - tAfterAcquire).count();
    }
    if (outSwapWaitMs) {
        *outSwapWaitMs = std::chrono::duration<float, std::milli>(tAfterAcquire - tBeforeSwap).count()
                       + std::chrono::duration<float, std::milli>(tEnd - tBeforeSubmit).count();
    }
    return true;
}

const char* SdlGpuPresenter::GetDriverName() const noexcept {
    return m_device ? SDL_GetGPUDeviceDriver(m_device) : "none";
}

const char* SdlGpuPresenter::GetPresentModeName() const noexcept {
    switch (m_activePresentMode) {
        case 2: return "MAILBOX";
        case 1: return "IMMEDIATE";
        default: return "VSYNC";
    }
}

} // namespace Folio::Backends
