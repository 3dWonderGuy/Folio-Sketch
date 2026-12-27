#pragma once
/**
 * =========================================================================================
 * @file folio_backends/sdl_gpu/sdl_gpu_presenter.hpp
 * @brief SDL3 GPU (Vulkan / D3D12 / Metal) Low-Latency Surface Presenter & Capsule Renderer
 * =========================================================================================
 */

#include <chrono>
#include <span>
#include "folio_backends/common/gl_capsule_renderer.hpp"
#include "folio_backends/common/surface_presenter.hpp"
#include "folio_backends/sdl_gpu/sdl_gpu_ink_renderer.hpp"

struct SDL_Window;

namespace Folio::Backends {

class SdlGpuPresenter final : public ISurfacePresenter {
public:
    SdlGpuPresenter() = default;
    ~SdlGpuPresenter() override;

    SdlGpuPresenter(const SdlGpuPresenter&) = delete;
    SdlGpuPresenter& operator=(const SdlGpuPresenter&) = delete;

    bool Init(void* sdlWindow = nullptr) override;
    bool InitWithDevice(SDL_Window* sdlWindow, SDL_GPUDevice* externalDevice);
    void Shutdown() override;

    bool BeginWetDraw(int* outWidth = nullptr, int* outHeight = nullptr) override;
    void EndWetDraw() const override;
    void Clear(float r = 0.0f, float g = 0.0f, float b = 0.0f, float a = 0.0f) override;

    bool SetPresentModeLowLatency(bool enableLowLatency);
    void SetLiveInkingState(bool isLiveInking);

    [[nodiscard]] bool NeedsDocRefresh(bool docDirty,
                                       bool uiDirty,
                                       bool hasActiveVideo,
                                       bool isLiveInking,
                                       double refreshIntervalMs = 16.6) const;

    bool BeginDocPass(SDL_GPUCommandBuffer* cmd, int* outWidth = nullptr, int* outHeight = nullptr);
    void EndDocPass();
    void BlitDocToScreen(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* swapTex, uint32_t swW, uint32_t swH);

    bool RenderWetOverlay(SDL_GPUCommandBuffer* cmd,
                          SDL_GPUTexture* targetTex,
                          uint32_t targetW,
                          uint32_t targetH,
                          std::span<const CapsuleInstance> wetInstances,
                          const CanvasTransform& transform,
                          float grainStrength = 0.0f,
                          float grainDensity = 0.25f,
                          int scissorX = 0,
                          int scissorY = 0,
                          int scissorW = 0,
                          int scissorH = 0);

    [[nodiscard]] SDL_GPUDevice* GetDevice() const noexcept { return m_device; }
    [[nodiscard]] SDL_GPUTexture* GetDocTexture() const noexcept { return m_docTex; }

    /**
     * @brief Draws fills and strokes, coat layers and blend modes included, into a texture of the
     *        swapchain's format, such as GetDocTexture(). Call outside any pass.
     */
    bool RenderBatches(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, uint32_t width, uint32_t height,
                       const CanvasTransform& transform, std::span<const InkBatch> batches,
                       const SDL_FColor* clear = nullptr);

    /** @brief How the edges of ink look from now on: soft, and how thin a line may get. */
    void SetEdgeStyle(const EdgeStyle& edge) { m_renderer.SetEdgeStyle(edge); }

    bool RenderFrame(std::span<const CapsuleInstance> committedInstances,
                     std::span<const CapsuleInstance> wetInstances,
                     const CanvasTransform& transform,
                     float grainStrength = 0.0f,
                     float grainDensity = 0.25f,
                     float* outEngineDrawMs = nullptr,
                     float* outSwapWaitMs = nullptr);

    [[nodiscard]] bool IsInitialized() const noexcept override { return m_initialized; }
    [[nodiscard]] int GetWidth() const noexcept override { return m_width; }
    [[nodiscard]] int GetHeight() const noexcept override { return m_height; }
    [[nodiscard]] BackendPlatform GetPlatform() const noexcept override { return BackendPlatform::Desktop; }
    [[nodiscard]] CoordinateConvention GetCoordinateConvention() const noexcept override {
        return CoordinateConvention::DesktopStandard;
    }
    [[nodiscard]] const char* GetDriverName() const noexcept;
    [[nodiscard]] const char* GetPresentModeName() const noexcept;

private:
    bool EnsureDocTexture(int width, int height);
    void DestroyDocTexture();

    SDL_Window* m_window = nullptr;
    SDL_GPUDevice* m_device = nullptr;
    bool m_ownsDevice = true;
    SdlGpuInkRenderer m_renderer;

    SDL_GPUTexture* m_docTex = nullptr;
    int m_docW = 0;
    int m_docH = 0;
    bool m_docTexValid = false;
    std::chrono::steady_clock::time_point m_lastDocRenderTime{};

    int m_width = 0;
    int m_height = 0;
    bool m_initialized = false;
    bool m_wasLiveInking = false;
    int m_activePresentMode = 0; // 0=VSYNC, 1=IMMEDIATE, 2=MAILBOX
};

} // namespace Folio::Backends
