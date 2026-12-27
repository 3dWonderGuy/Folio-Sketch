/**
 * =========================================================================================
 * @file folio_backends/sdl_gpu/sdl_gpu_ink_renderer.cpp
 * @brief SDL_GPU capsule, fill and coat layer drawing.
 * =========================================================================================
 */

#include "folio_backends/sdl_gpu/sdl_gpu_ink_renderer.hpp"
#include "folio_backends/sdl_gpu/sdl_gpu_shaders.hpp"

#include <SDL3/SDL.h>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <iostream>

namespace Folio::Backends {

namespace {

constexpr SDL_GPUTextureFormat kLayerFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

struct CanvasUniforms {
    float transform[4]; // panX, panY, zoom, soft edge in pixels
    float viewport[2];
    float thin[2];      // Thinnest line in pixels, and how pale it may get
};
static_assert(sizeof(RasterDabInstance) == sizeof(CapsuleInstance), "both share the instance buffer");

struct StampUniforms {
    float brush[4];    // (tipShape, aspectRatio, wetEdge, 0)
    float material[4]; // (pattern, toothDepth, toothScaleMm, absorbency)
};
struct BrushUniforms {
    float transform[4]; // As above
    float grain[2];
    float softness;
    float pad;
};

constexpr float kUnitQuad[12] = { -1, -1, 1, -1, 1, 1, -1, -1, 1, 1, -1, 1 };

struct Blend {
    SDL_GPUBlendFactor srcColor, dstColor, srcAlpha, dstAlpha;
    SDL_GPUBlendOp op;
};
constexpr Blend kOver{ SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                       SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDOP_ADD };
constexpr Blend kMultiply{ SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                           SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDOP_ADD };
constexpr Blend kAdd{ SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE,
                      SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDOP_ADD };
constexpr Blend kUnion{ SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE,
                        SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDOP_MAX };

// What is drawn takes the place of what was there
constexpr Blend kReplace{ SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO,
                          SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ZERO, SDL_GPU_BLENDOP_ADD };

struct ShaderCode { ///< One shader in every format it was built in
    std::span<const uint8_t> spirv, msl, dxil;
};
#define FOLIO_SHADER(name) ShaderCode{ SdlGpuShaders::name##Spv, SdlGpuShaders::name##Msl, SdlGpuShaders::name##Dxil }

SDL_GPUShader* Shader(SDL_GPUDevice* device, const ShaderCode& code, SDL_GPUShaderStage stage,
                      uint32_t uniforms, uint32_t samplers = 0) {
    const SDL_GPUShaderFormat accepted = SDL_GetGPUShaderFormats(device);
    SDL_GPUShaderCreateInfo info{};
    std::span<const uint8_t> bytes = code.spirv;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    if (!(accepted & SDL_GPU_SHADERFORMAT_SPIRV)) {
        if (accepted & SDL_GPU_SHADERFORMAT_DXIL) {
            bytes = code.dxil;
            info.format = SDL_GPU_SHADERFORMAT_DXIL;
        } else {
            bytes = code.msl;
            info.format = SDL_GPU_SHADERFORMAT_MSL;
            info.entrypoint = "main0"; // "main" is reserved in Metal
        }
    }
    info.code = bytes.data();
    info.code_size = bytes.size();
    info.stage = stage;
    info.num_uniform_buffers = uniforms;
    info.num_samplers = samplers;
    return SDL_CreateGPUShader(device, &info);
}

SDL_GPUGraphicsPipeline* Pipeline(SDL_GPUDevice* device, SDL_GPUShader* vs, SDL_GPUShader* fs,
                                  SDL_GPUTextureFormat format, const Blend& blend,
                                  std::span<const SDL_GPUVertexBufferDescription> buffers = {},
                                  std::span<const SDL_GPUVertexAttribute> attributes = {}) {
    if (!vs || !fs) return nullptr;
    SDL_GPUColorTargetDescription color{};
    color.format = format;
    color.blend_state.enable_blend = true;
    color.blend_state.src_color_blendfactor = blend.srcColor;
    color.blend_state.dst_color_blendfactor = blend.dstColor;
    color.blend_state.color_blend_op = blend.op;
    color.blend_state.src_alpha_blendfactor = blend.srcAlpha;
    color.blend_state.dst_alpha_blendfactor = blend.dstAlpha;
    color.blend_state.alpha_blend_op = blend.op;

    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = vs;
    info.fragment_shader = fs;
    info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.vertex_input_state.vertex_buffer_descriptions = buffers.data();
    info.vertex_input_state.num_vertex_buffers = static_cast<Uint32>(buffers.size());
    info.vertex_input_state.vertex_attributes = attributes.data();
    info.vertex_input_state.num_vertex_attributes = static_cast<Uint32>(attributes.size());
    info.target_info.color_target_descriptions = &color;
    info.target_info.num_color_targets = 1;
    return SDL_CreateGPUGraphicsPipeline(device, &info);
}

} // namespace

bool SdlGpuInkRenderer::Init(SDL_GPUDevice* device, SDL_GPUTextureFormat targetFormat) {
    Shutdown();
    if (!device) return false;
    m_device = device;

    const auto vertex = SDL_GPU_SHADERSTAGE_VERTEX;
    const auto fragment = SDL_GPU_SHADERSTAGE_FRAGMENT;
    SDL_GPUShader* capsuleVs = Shader(device, FOLIO_SHADER(kCapsuleVert), vertex, 1);
    SDL_GPUShader* capsuleFs = Shader(device, FOLIO_SHADER(kCapsuleFrag), fragment, 1);
    SDL_GPUShader* fillVs = Shader(device, FOLIO_SHADER(kFillVert), vertex, 1);
    SDL_GPUShader* fillFs = Shader(device, FOLIO_SHADER(kFillFrag), fragment, 0);
    SDL_GPUShader* compositeVs = Shader(device, FOLIO_SHADER(kCompositeVert), vertex, 0);
    SDL_GPUShader* compositeFs = Shader(device, FOLIO_SHADER(kCompositeFrag), fragment, 1, 1);
    SDL_GPUShader* clearFs = Shader(device, FOLIO_SHADER(kClearFrag), fragment, 0);
    SDL_GPUShader* rasterVs = Shader(device, FOLIO_SHADER(kRasterVert), vertex, 2);
    SDL_GPUShader* rasterFs = Shader(device, FOLIO_SHADER(kRasterFrag), fragment, 1);

    const SDL_GPUVertexBufferDescription capsuleBuffers[] = {
        { 0, 2 * sizeof(float), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 },
        { 1, sizeof(CapsuleInstance), SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0 },
    };
    const auto at = [](size_t offset) { return static_cast<Uint32>(offset); };
    const SDL_GPUVertexAttribute capsuleAttributes[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 0 },
        { 1, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, at(offsetof(CapsuleInstance, pointA)) },
        { 2, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, at(offsetof(CapsuleInstance, pointB)) },
        { 3, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, at(offsetof(CapsuleInstance, radii)) },
        { 4, 1, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, at(offsetof(CapsuleInstance, colorRgba)) },
        { 5, 1, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, at(offsetof(CapsuleInstance, colorRgbaEnd)) },
    };
    const SDL_GPUVertexBufferDescription dabBuffers[] = {
        { 0, 2 * sizeof(float), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 },
        { 1, sizeof(RasterDabInstance), SDL_GPU_VERTEXINPUTRATE_INSTANCE, 0 },
    };
    const SDL_GPUVertexAttribute dabAttributes[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 0 },
        { 1, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, at(offsetof(RasterDabInstance, center)) },
        { 2, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, at(offsetof(RasterDabInstance, radius)) },
        { 3, 1, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, at(offsetof(RasterDabInstance, colorRgba)) },
        { 4, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, at(offsetof(RasterDabInstance, hardness)) },
    };
    const SDL_GPUVertexBufferDescription fillBuffers[] = { { 0, sizeof(FillVertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 } };
    const SDL_GPUVertexAttribute fillAttributes[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, at(offsetof(FillVertex, x)) },
        { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, at(offsetof(FillVertex, colorRgba)) },
    };

    m_capsules = Pipeline(device, capsuleVs, capsuleFs, targetFormat, kOver, capsuleBuffers, capsuleAttributes);
    m_capsulesUnion = Pipeline(device, capsuleVs, capsuleFs, kLayerFormat, kUnion, capsuleBuffers, capsuleAttributes);
    m_capsulesAdded = Pipeline(device, capsuleVs, capsuleFs, kLayerFormat, kOver, capsuleBuffers, capsuleAttributes);
    m_clear = Pipeline(device, compositeVs, clearFs, kLayerFormat, kReplace);
    m_fill = Pipeline(device, fillVs, fillFs, targetFormat, kOver, fillBuffers, fillAttributes);
    m_dabs = Pipeline(device, rasterVs, rasterFs, targetFormat, kOver, dabBuffers, dabAttributes);
    const Blend* blends[] = { &kOver, &kMultiply, &kAdd };
    for (int i = 0; i < 3; ++i) m_composite[i] = Pipeline(device, compositeVs, compositeFs, targetFormat, *blends[i]);
    for (SDL_GPUShader* shader : { capsuleVs, capsuleFs, fillVs, fillFs, compositeVs, compositeFs, clearFs, rasterVs,
                                   rasterFs }) {
        if (shader) SDL_ReleaseGPUShader(device, shader);
    }

    SDL_GPUSamplerCreateInfo sampler{}; // nearest, clamped: the layer is read texel for texel
    m_sampler = SDL_CreateGPUSampler(device, &sampler);

    SDL_GPUBufferCreateInfo quad{};
    quad.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    quad.size = sizeof(kUnitQuad);
    m_quad = SDL_CreateGPUBuffer(device, &quad);
    SDL_GPUTransferBufferCreateInfo upload{};
    upload.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    upload.size = sizeof(kUnitQuad);
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device, &upload);

    if (!m_capsules || !m_capsulesUnion || !m_capsulesAdded || !m_clear || !m_fill || !m_dabs || !m_composite[0] || !m_composite[1] || !m_composite[2] ||
        !m_sampler || !m_quad || !transfer) {
        std::cerr << "[SdlGpuInkRenderer] Init failed: " << SDL_GetError() << std::endl;
        if (transfer) SDL_ReleaseGPUTransferBuffer(device, transfer);
        Shutdown();
        return false;
    }
    std::memcpy(SDL_MapGPUTransferBuffer(device, transfer, false), kUnitQuad, sizeof(kUnitQuad));
    SDL_UnmapGPUTransferBuffer(device, transfer);
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    const SDL_GPUTransferBufferLocation from{ transfer, 0 };
    const SDL_GPUBufferRegion to{ m_quad, 0, sizeof(kUnitQuad) };
    SDL_UploadToGPUBuffer(copy, &from, &to, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
    return true;
}

void SdlGpuInkRenderer::Shutdown() {
    if (!m_device) return;
    Release(m_instances);
    Release(m_vertices);
    Release(m_indices);
    for (SDL_GPUGraphicsPipeline** pipeline : { &m_capsules, &m_capsulesUnion, &m_capsulesAdded, &m_clear, &m_fill, &m_dabs, &m_composite[0],
                                                &m_composite[1], &m_composite[2] }) {
        if (*pipeline) SDL_ReleaseGPUGraphicsPipeline(m_device, *pipeline);
        *pipeline = nullptr;
    }
    if (m_sampler) SDL_ReleaseGPUSampler(m_device, m_sampler);
    if (m_quad) SDL_ReleaseGPUBuffer(m_device, m_quad);
    if (m_layer) SDL_ReleaseGPUTexture(m_device, m_layer);
    m_sampler = nullptr;
    m_quad = nullptr;
    m_layer = nullptr;
    m_layerW = m_layerH = 0;
    m_device = nullptr;
}

void SdlGpuInkRenderer::Release(Stream& stream) {
    if (stream.buffer) SDL_ReleaseGPUBuffer(m_device, stream.buffer);
    if (stream.transfer) SDL_ReleaseGPUTransferBuffer(m_device, stream.transfer);
    stream = {};
}

bool SdlGpuInkRenderer::Reserve(Stream& stream, uint32_t bytes, SDL_GPUBufferUsageFlags usage) {
    if (bytes <= stream.capacity) return true;
    const uint32_t capacity = std::max({ bytes, stream.capacity * 2, 65536u });
    Release(stream);
    SDL_GPUBufferCreateInfo info{};
    info.usage = usage;
    info.size = capacity;
    stream.buffer = SDL_CreateGPUBuffer(m_device, &info);
    SDL_GPUTransferBufferCreateInfo upload{};
    upload.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    upload.size = capacity;
    stream.transfer = SDL_CreateGPUTransferBuffer(m_device, &upload);
    if (!stream.buffer || !stream.transfer) {
        Release(stream);
        return false;
    }
    stream.capacity = capacity;
    return true;
}

bool SdlGpuInkRenderer::EnsureLayer(uint32_t width, uint32_t height) {
    if (m_layer && m_layerW == width && m_layerH == height) return true;
    if (m_layer) SDL_ReleaseGPUTexture(m_device, m_layer);
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = kLayerFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    m_layer = SDL_CreateGPUTexture(m_device, &info);
    m_layerW = m_layer ? width : 0;
    m_layerH = m_layer ? height : 0;
    return m_layer != nullptr;
}

void SdlGpuInkRenderer::SetEdgeStyle(const EdgeStyle& edge) {
    m_edge.softEdgePx = std::clamp(edge.softEdgePx, 0.5f, 4.0f);
    m_edge.thinnestPx = std::clamp(edge.thinnestPx, 0.0f, 3.0f);
    m_edge.palest = std::clamp(edge.palest, 0.0f, 1.0f);
}

SDL_Rect SdlGpuInkRenderer::FindBox(std::span<const CapsuleInstance> capsules, const CanvasTransform& transform,
                                    const SDL_Rect& limit) const {
    float left = capsules.front().pointA.x, right = left;
    float top = capsules.front().pointA.y, bottom = top;
    for (const CapsuleInstance& c : capsules) {
        const float radius = std::max(c.radii.x, c.radii.y);
        left = std::min({ left, c.pointA.x - radius, c.pointB.x - radius });
        right = std::max({ right, c.pointA.x + radius, c.pointB.x + radius });
        top = std::min({ top, c.pointA.y - radius, c.pointB.y - radius });
        bottom = std::max({ bottom, c.pointA.y + radius, c.pointB.y + radius });
    }
    const float margin = m_edge.GetMarginPx();
    // Never outside the limit, where the numbers could get too large for an int
    const auto pixel = [&](float mm, float pan, float beside, int from, int size) {
        return std::clamp(mm * transform.zoom + pan + beside, static_cast<float>(from),
                          static_cast<float>(from + size));
    };
    const int x0 = static_cast<int>(std::floor(pixel(left, transform.panX, -margin, limit.x, limit.w)));
    const int y0 = static_cast<int>(std::floor(pixel(top, transform.panY, -margin, limit.y, limit.h)));
    const int x1 = static_cast<int>(std::ceil(pixel(right, transform.panX, margin, limit.x, limit.w)));
    const int y1 = static_cast<int>(std::ceil(pixel(bottom, transform.panY, margin, limit.y, limit.h)));
    return { x0, y0, x1 - x0, y1 - y0 };
}

bool SdlGpuInkRenderer::Render(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* target, uint32_t width, uint32_t height,
                               const CanvasTransform& transform, std::span<const InkBatch> batches,
                               const SDL_FColor* clear, const SDL_Rect* scissor) {
    if (!m_device || !cmd || !target || width == 0 || height == 0) return false;

    // 1. Everything the frame draws goes into one upload
    size_t capsules = 0, vertices = 0, indices = 0;
    for (const InkBatch& batch : batches) {
        if (batch.fill) {
            vertices += batch.fill->vertices.size();
            indices += batch.fill->indices.size();
        } else {
            capsules += batch.capsules.size() + batch.dabs.size();
        }
    }
    const auto instanceBytes = static_cast<uint32_t>(capsules * sizeof(CapsuleInstance));
    const auto vertexBytes = static_cast<uint32_t>(vertices * sizeof(FillVertex));
    const auto indexBytes = static_cast<uint32_t>(indices * sizeof(uint32_t));
    if (!Reserve(m_instances, instanceBytes, SDL_GPU_BUFFERUSAGE_VERTEX) ||
        !Reserve(m_vertices, vertexBytes, SDL_GPU_BUFFERUSAGE_VERTEX) ||
        !Reserve(m_indices, indexBytes, SDL_GPU_BUFFERUSAGE_INDEX)) {
        return false;
    }

    const auto map = [&](const Stream& stream, uint32_t bytes) {
        return bytes ? static_cast<std::byte*>(SDL_MapGPUTransferBuffer(m_device, stream.transfer, true)) : nullptr;
    };
    std::byte* instanceData = map(m_instances, instanceBytes);
    std::byte* vertexData = map(m_vertices, vertexBytes);
    std::byte* indexData = map(m_indices, indexBytes);
    if ((instanceBytes && !instanceData) || (vertexBytes && !vertexData) || (indexBytes && !indexData)) return false;
    const auto append = [](std::byte*& to, const void* from, size_t bytes) {
        if (!bytes) return;
        std::memcpy(to, from, bytes);
        to += bytes;
    };
    for (const InkBatch& batch : batches) {
        if (batch.fill) {
            append(vertexData, batch.fill->vertices.data(), batch.fill->vertices.size() * sizeof(FillVertex));
            append(indexData, batch.fill->indices.data(), batch.fill->indices.size() * sizeof(uint32_t));
        } else {
            append(instanceData, batch.capsules.data(), batch.capsules.size_bytes());
            append(instanceData, batch.dabs.data(), batch.dabs.size_bytes());
        }
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    const auto upload = [&](const Stream& stream, uint32_t bytes) {
        if (!bytes) return;
        SDL_UnmapGPUTransferBuffer(m_device, stream.transfer);
        const SDL_GPUTransferBufferLocation from{ stream.transfer, 0 };
        const SDL_GPUBufferRegion to{ stream.buffer, 0, bytes };
        SDL_UploadToGPUBuffer(copy, &from, &to, true);
    };
    upload(m_instances, instanceBytes);
    upload(m_vertices, vertexBytes);
    upload(m_indices, indexBytes);
    SDL_EndGPUCopyPass(copy);

    // 2. Draw in order. A layered coat leaves the page, fills the layer, and comes back
    CanvasUniforms canvas{ { transform.panX, transform.panY, transform.zoom, m_edge.softEdgePx },
                           { static_cast<float>(width), static_cast<float>(height) },
                           { m_edge.thinnestPx, m_edge.palest } };
    SDL_PushGPUVertexUniformData(cmd, 0, &canvas, sizeof(canvas));

    SDL_GPURenderPass* page = nullptr;
    bool cleared = false;
    const auto openPage = [&] {
        if (page) return;
        SDL_GPUColorTargetInfo info{};
        info.texture = target;
        info.load_op = SDL_GPU_LOADOP_LOAD;
        info.store_op = SDL_GPU_STOREOP_STORE;
        if (clear && !cleared) {
            info.load_op = SDL_GPU_LOADOP_CLEAR;
            info.clear_color = *clear;
        }
        cleared = true;
        page = SDL_BeginGPURenderPass(cmd, &info, 1, nullptr);
        if (scissor) SDL_SetGPUScissor(page, scissor);
    };
    const auto closePage = [&] {
        if (page) SDL_EndGPURenderPass(page);
        page = nullptr;
    };
    const auto drawCapsules = [&](SDL_GPURenderPass* pass, SDL_GPUGraphicsPipeline* pipeline,
                                  size_t first, size_t count, const CapsuleBrush& brush) {
        SDL_BindGPUGraphicsPipeline(pass, pipeline);
        const SDL_GPUBufferBinding bindings[2] = {
            { m_quad, 0 },
            { m_instances.buffer, static_cast<Uint32>(first * sizeof(CapsuleInstance)) },
        };
        SDL_BindGPUVertexBuffers(pass, 0, bindings, 2);
        const BrushUniforms uniforms{ { transform.panX, transform.panY, transform.zoom, m_edge.softEdgePx },
                                      { brush.grain, brush.grainScale }, brush.softness, 0 };
        SDL_PushGPUFragmentUniformData(cmd, 0, &uniforms, sizeof(uniforms));
        SDL_DrawGPUPrimitives(pass, 6, static_cast<Uint32>(count), 0, 0);
    };

    size_t firstCapsule = 0, firstVertex = 0, firstIndex = 0;
    for (const InkBatch& batch : batches) {
        if (batch.fill) {
            if (!batch.fill->indices.empty()) {
                openPage();
                SDL_BindGPUGraphicsPipeline(page, m_fill);
                const SDL_GPUBufferBinding vertexBinding{ m_vertices.buffer, 0 };
                SDL_BindGPUVertexBuffers(page, 0, &vertexBinding, 1);
                const SDL_GPUBufferBinding indexBinding{ m_indices.buffer, 0 };
                SDL_BindGPUIndexBuffer(page, &indexBinding, SDL_GPU_INDEXELEMENTSIZE_32BIT);
                SDL_DrawGPUIndexedPrimitives(page, static_cast<Uint32>(batch.fill->indices.size()), 1,
                                             static_cast<Uint32>(firstIndex), static_cast<Sint32>(firstVertex), 0);
            }
            firstVertex += batch.fill->vertices.size();
            firstIndex += batch.fill->indices.size();
            continue;
        }
        PlanCoats(batch.capsules, batch.coatEnds, batch.coats, batch.brush, m_plan);
        for (const CoatDraw& draw : m_plan) {
            if (!draw.layered) {
                openPage();
                drawCapsules(page, m_capsules, firstCapsule + draw.first, draw.count, draw.brush);
                continue;
            }
            // Only the part with this ink is emptied and put on the page: a word covers little of it
            const SDL_Rect everything{ 0, 0, static_cast<int>(width), static_cast<int>(height) };
            const SDL_Rect box = FindBox(batch.capsules.subspan(draw.first, draw.count), transform,
                                         scissor ? *scissor : everything);
            if (box.w <= 0 || box.h <= 0 || !EnsureLayer(width, height)) continue;
            closePage();
            SDL_GPUColorTargetInfo info{};
            info.texture = m_layer;
            info.load_op = SDL_GPU_LOADOP_LOAD;
            info.store_op = SDL_GPU_STOREOP_STORE;
            SDL_GPURenderPass* layer = SDL_BeginGPURenderPass(cmd, &info, 1, nullptr);
            SDL_SetGPUScissor(layer, &box);
            SDL_BindGPUGraphicsPipeline(layer, m_clear);
            SDL_DrawGPUPrimitives(layer, 3, 1, 0, 0);
            drawCapsules(layer, draw.brush.addsUp ? m_capsulesAdded : m_capsulesUnion, firstCapsule + draw.first, draw.count, draw.brush);
            SDL_EndGPURenderPass(layer);

            openPage();
            const int mode = draw.brush.blend == CoatBlendMode::Multiply ? 1
                           : draw.brush.blend == CoatBlendMode::Add ? 2 : 0;
            SDL_BindGPUGraphicsPipeline(page, m_composite[mode]);
            const SDL_GPUTextureSamplerBinding source{ m_layer, m_sampler };
            SDL_BindGPUFragmentSamplers(page, 0, &source, 1);
            const float opacity[4] = { draw.brush.opacity, 0, 0, 0 };
            SDL_PushGPUFragmentUniformData(cmd, 0, opacity, sizeof(opacity));
            SDL_SetGPUScissor(page, &box);
            SDL_DrawGPUPrimitives(page, 3, 1, 0, 0);
            SDL_SetGPUScissor(page, scissor ? scissor : &everything);
        }
        firstCapsule += batch.capsules.size();

        if (!batch.dabs.empty() && batch.stamp) {
            openPage();
            SDL_BindGPUGraphicsPipeline(page, m_dabs);
            const SDL_GPUBufferBinding bindings[2] = {
                { m_quad, 0 },
                { m_instances.buffer, static_cast<Uint32>(firstCapsule * sizeof(CapsuleInstance)) },
            };
            SDL_BindGPUVertexBuffers(page, 0, bindings, 2);
            const SurfaceMaterial material = batch.material ? *batch.material : SurfaceMaterial::SmoothPaper();
            const StampUniforms uniforms{
                { static_cast<float>(static_cast<uint8_t>(batch.stamp->tipShape)),
                  std::clamp(batch.stamp->aspectRatio, 0.1f, 1.0f), std::clamp(batch.stamp->wetEdge, 0.0f, 1.0f), 0 },
                { static_cast<float>(static_cast<uint8_t>(material.pattern)), std::clamp(material.toothDepth, 0.0f, 1.0f),
                  std::max(material.toothScaleMm, 0.05f), std::clamp(material.absorbency, 0.0f, 1.0f) } };
            SDL_PushGPUVertexUniformData(cmd, 1, uniforms.brush, sizeof(uniforms.brush));
            SDL_PushGPUFragmentUniformData(cmd, 0, &uniforms, sizeof(uniforms));
            SDL_DrawGPUPrimitives(page, 6, static_cast<Uint32>(batch.dabs.size()), 0, 0);
        }
        firstCapsule += batch.dabs.size(); // dabs share the instance buffer
    }
    if (clear && !cleared) openPage(); // nothing to draw, but the target still has to be cleared
    closePage();
    return true;
}

} // namespace Folio::Backends
