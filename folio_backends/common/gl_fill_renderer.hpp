#pragma once
/**
 * @file folio_backends/common/gl_fill_renderer.hpp
 * @brief Draws FillMesh triangles (OpenGL ES 3.0 / Core 3.3).
 *
 * Draw calls happen in the order you make them: draw a shape's fill before its outline capsules,
 * and after everything that should lie underneath.
 */

#include "folio_backends/common/gl_capsule_renderer.hpp"
#include "pipelines/fill/ink_fill.hpp"

namespace Folio::Backends {

class GlFillRenderer {
public:
    GlFillRenderer() = default;
    ~GlFillRenderer() { Shutdown(); }
    GlFillRenderer(const GlFillRenderer&) = delete;
    GlFillRenderer& operator=(const GlFillRenderer&) = delete;

    bool Init();
    void Shutdown();
    void Render(const FillMesh& mesh, const CanvasTransform& transform, int vpWidth, int vpHeight,
                const float* surfaceTransform = nullptr);

private:
    unsigned int m_program = 0, m_vao = 0, m_vbo = 0, m_ibo = 0;
    int m_locTransform = -1, m_locViewport = -1, m_locSurfaceTransform = -1;
};

} // namespace Folio::Backends
