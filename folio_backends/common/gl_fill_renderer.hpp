// Draws the inside of shapes and filled areas with OpenGL: version 3.3 on the desktop, OpenGL ES
// 3.0 on Android.
//
//   Folio::Backends::GlFillRenderer renderer;
//   renderer.Init();                                     // Once, with a current OpenGL context
//   Folio::FillGeometry fill = Folio::Fill(shape, style, softEdgeMm);
//   renderer.Render(fill.mesh, view, widthPx, heightPx);
//
// It draws on top of what is already there. So draw a fill before the outline of its shape. The
// lines of a hatched fill, FillGeometry::lines, are capsules: GlCapsuleRenderer draws those.
//
// How it works: the library has already cut the area into triangles, with a color at each corner.
// The graphics chip only fills them in. The soft edge is made of triangles too, that fade away.

#ifndef FOLIO_BACKENDS_COMMON_GL_FILL_RENDERER_HPP_
#define FOLIO_BACKENDS_COMMON_GL_FILL_RENDERER_HPP_

#include "folio_backends/common/gl_capsule_renderer.hpp"  // CanvasTransform
#include "pipelines/fill/ink_fill.hpp"

namespace Folio::Backends {

// Not thread safe. Use it, and destroy it, where its OpenGL context is current.
class GlFillRenderer {
 private:
  unsigned int m_program = 0;
  int m_viewPlace = -1;  // Where the shader expects each value
  int m_sizePlace = -1;
  int m_surfacePlace = -1;

  unsigned int m_layout = 0;   // What the bytes in the buffers mean
  unsigned int m_corners = 0;  // The corners of this call
  unsigned int m_order = 0;    // Which three of them make each triangle

 public:
  GlFillRenderer() = default;
  ~GlFillRenderer() { Shutdown(); }
  GlFillRenderer(const GlFillRenderer&) = delete;
  GlFillRenderer& operator=(const GlFillRenderer&) = delete;

  // Prepares the graphics chip. Returns false if it cannot draw fills; the log then says why.
  bool Init();
  // Gives everything back. Init may be called again afterwards.
  void Shutdown();

  // Draws one fill. The view, size and surfaceTransform are as in GlCapsuleRenderer::Render.
  // Blending stays on, set for colors that are already multiplied by their opacity.
  void Render(const FillMesh& mesh, const CanvasTransform& view, int widthPx, int heightPx,
              const float* surfaceTransform = nullptr);
};

}  // namespace Folio::Backends

#endif  // FOLIO_BACKENDS_COMMON_GL_FILL_RENDERER_HPP_
