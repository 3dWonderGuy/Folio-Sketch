#include "folio_backends/common/gl_fill_renderer.hpp"

#include "folio_backends/common/display_surface_transform.hpp"
#include "folio_backends/common/gl_program.hpp"

#if defined(__ANDROID__)
#include <GLES3/gl3.h>
#elif defined(_WIN32)
#include "folio_backends/common/gl_loader.hpp"
#else
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#endif

#include <cstddef>
#include <cstdint>
#include <string>

namespace Folio::Backends {
namespace {

// Runs for each corner, and says where on the screen it goes. ComputeNdc comes from
// display_surface_transform.cpp.
constexpr const char* kVertexShader = R"(
layout(location = 0) in vec2 aPos;    // mm. See FillVertex.
layout(location = 1) in vec4 aColor;
uniform vec4 uTransform;              // panX, panY, zoom, not used
uniform vec2 uViewport;               // Pixels
uniform mat4 uSurfaceTransform;
out vec4 vColor;
void main() {
    gl_Position = ComputeNdc(aPos * uTransform.z + uTransform.xy, uViewport, uSurfaceTransform);
    vColor = aColor;
}
)";

// Runs for each pixel. Its color is a mix of those at the three corners.
constexpr const char* kFragmentShader = R"(
in vec4 vColor;
out vec4 fragColor;
void main() { fragColor = vColor; }
)";

}  // namespace

bool GlFillRenderer::Init() {
  if (m_program) return true;

  const std::string version = kShaderVersion;
  m_program =
      MakeProgram("Fill", version + GetGlslNdcSnippet() + kVertexShader, version + kFragmentShader);
  if (!m_program) return false;
  m_viewPlace = glGetUniformLocation(m_program, "uTransform");
  m_sizePlace = glGetUniformLocation(m_program, "uViewport");
  m_surfacePlace = glGetUniformLocation(m_program, "uSurfaceTransform");

  glGenVertexArrays(1, &m_layout);
  glGenBuffers(1, &m_corners);
  glGenBuffers(1, &m_order);
  glBindVertexArray(m_layout);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_order);  // The layout remembers this one
  glBindBuffer(GL_ARRAY_BUFFER, m_corners);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(FillVertex),
                        reinterpret_cast<const void*>(offsetof(FillVertex, x)));
  // The bytes 0 to 255 become 0 to 1
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(FillVertex),
                        reinterpret_cast<const void*>(offsetof(FillVertex, colorRgba)));
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  return true;
}

void GlFillRenderer::Shutdown() {
  // Without Init there may be no OpenGL at all
  if (!m_program) return;
  glDeleteBuffers(1, &m_corners);
  glDeleteBuffers(1, &m_order);
  glDeleteVertexArrays(1, &m_layout);
  glDeleteProgram(m_program);
  m_program = m_layout = m_corners = m_order = 0;
}

void GlFillRenderer::Render(const FillMesh& mesh, const CanvasTransform& view, int widthPx,
                            int heightPx, const float* surfaceTransform) {
  if (!m_program || mesh.indices.empty() || widthPx <= 0 || heightPx <= 0) return;

  glDisable(GL_CULL_FACE);
  glDisable(GL_DEPTH_TEST);
  glEnable(GL_BLEND);
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
  glUseProgram(m_program);
  glUniform4f(m_viewPlace, view.panX, view.panY, view.zoom, 0.0f);
  glUniform2f(m_sizePlace, static_cast<float>(widthPx), static_cast<float>(heightPx));
  glUniformMatrix4fv(m_surfacePlace, 1, GL_FALSE,
                     surfaceTransform ? surfaceTransform : kIdentityMatrix4x4.data());

  glBindVertexArray(m_layout);
  glBindBuffer(GL_ARRAY_BUFFER, m_corners);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.vertices.size() * sizeof(FillVertex)),
               mesh.vertices.data(), GL_STREAM_DRAW);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER,
               static_cast<GLsizeiptr>(mesh.indices.size() * sizeof(uint32_t)), mesh.indices.data(),
               GL_STREAM_DRAW);
  glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indices.size()), GL_UNSIGNED_INT, nullptr);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glUseProgram(0);
}

}  // namespace Folio::Backends
