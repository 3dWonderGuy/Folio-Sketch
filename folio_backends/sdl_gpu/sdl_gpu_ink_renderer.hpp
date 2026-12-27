#pragma once
/**
 * =========================================================================================
 * @file folio_backends/sdl_gpu/sdl_gpu_ink_renderer.hpp
 * @brief Draws ink into any SDL_GPU texture: capsules, triangle fills, coat layers and
 *        blend modes, with the same results as the OpenGL renderers.
 * =========================================================================================
 */

#include <span>
#include <vector>
#include <SDL3/SDL_gpu.h>
#include "pipelines/raster/surface_material.hpp"
#include "folio_backends/common/coat_plan.hpp"
#include "pipelines/raster/ink_raster.hpp"
#include "pipelines/fill/ink_fill.hpp"

namespace Folio::Backends {

/**
 * @brief One thing on the page: a fill, a stroke's capsules, or a raster brush's stamps. Batches draw in order, so a
 *        fill goes above earlier objects and below the outline that follows it.
 */
struct InkBatch {
    const FillMesh* fill = nullptr;               ///< Set for a fill; the fields below are then unused
    std::span<const CapsuleInstance> capsules{};
    std::span<const uint32_t> coatEnds{};         ///< From BuildBrushCapsules; empty for plain ink
    std::span<const BrushCoatSpec> coats{};       ///< The recipe's coats, for blend modes
    CapsuleBrush brush{};

    std::span<const RasterDabInstance> dabs{};    ///< Raster brush stamps, with the two below
    const RasterBrushConfig* stamp = nullptr;
    const SurfaceMaterial* material = nullptr;     ///< Null means smooth paper
};

class SdlGpuInkRenderer {
public:
    SdlGpuInkRenderer() = default;
    ~SdlGpuInkRenderer() { Shutdown(); }
    SdlGpuInkRenderer(const SdlGpuInkRenderer&) = delete;
    SdlGpuInkRenderer& operator=(const SdlGpuInkRenderer&) = delete;

    /** @param targetFormat Format of the textures Render draws into. */
    bool Init(SDL_GPUDevice* device, SDL_GPUTextureFormat targetFormat);
    void Shutdown();

    /**
     * @brief Records the uploads and passes into cmd. Call outside any pass.
     * @param clear   Clears the target first; null keeps what is there.
     * @param scissor Limits drawing to part of the target; null draws everywhere.
     */
    bool Render(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, uint32_t width, uint32_t height,
                const CanvasTransform& transform, std::span<const InkBatch> batches,
                const SDL_FColor* clear = nullptr, const SDL_Rect* scissor = nullptr);

    /** @brief How the edges of ink look from now on. Values outside their range are moved into it. */
    void SetEdgeStyle(const EdgeStyle& edge);
    [[nodiscard]] const EdgeStyle& GetEdgeStyle() const { return m_edge; }

private:
    struct Stream { ///< A vertex or index buffer refilled every frame
        SDL_GPUBuffer* buffer = nullptr;
        SDL_GPUTransferBuffer* transfer = nullptr;
        uint32_t capacity = 0;
    };

    bool Reserve(Stream& stream, uint32_t bytes, SDL_GPUBufferUsageFlags usage);
    void Release(Stream& stream);
    bool EnsureLayer(uint32_t width, uint32_t height);
    /// The pixels these capsules can reach, inside `limit`. Empty if they are not in it.
    [[nodiscard]] SDL_Rect FindBox(std::span<const CapsuleInstance> capsules, const CanvasTransform& transform,
                                   const SDL_Rect& limit) const;

    SDL_GPUDevice* m_device = nullptr;
    SDL_GPUGraphicsPipeline* m_capsules = nullptr;      ///< Over the page
    SDL_GPUGraphicsPipeline* m_capsulesUnion = nullptr; ///< MAX, into the layer
    SDL_GPUGraphicsPipeline* m_capsulesAdded = nullptr; ///< Adding up, into the layer: a pencil
    SDL_GPUGraphicsPipeline* m_clear = nullptr;         ///< Empties a part of the layer
    SDL_GPUGraphicsPipeline* m_fill = nullptr;
    SDL_GPUGraphicsPipeline* m_dabs = nullptr;
    SDL_GPUGraphicsPipeline* m_composite[3] = {};       ///< Normal, multiply, add
    SDL_GPUSampler* m_sampler = nullptr;
    SDL_GPUBuffer* m_quad = nullptr;
    SDL_GPUTexture* m_layer = nullptr;
    uint32_t m_layerW = 0, m_layerH = 0;
    Stream m_instances, m_vertices, m_indices;
    std::vector<CoatDraw> m_plan;
    EdgeStyle m_edge;
};

} // namespace Folio::Backends
