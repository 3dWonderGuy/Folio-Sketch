#include "folio_backends/common/gl_fill_renderer.hpp"
#include "folio_backends/common/display_surface_transform.hpp"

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
#include <iostream>
#include <string>

namespace Folio::Backends {

bool GlFillRenderer::Init() {
    if (m_program) return true;
#if defined(__ANDROID__)
    const std::string header = "#version 300 es\nprecision highp float;\n";
#else
    const std::string header = "#version 330 core\n";
#endif
    const std::string vertex = header + GetGlslNdcSnippet() +
        "layout(location = 0) in vec2 aPos;\n"
        "layout(location = 1) in vec4 aColor;\n"
        "uniform vec4 uTransform; // (panX, panY, zoom, unused)\n"
        "uniform vec2 uViewport;\n"
        "uniform mat4 uSurfaceTransform;\n"
        "out vec4 vColor;\n"
        "void main() {\n"
        "    gl_Position = ComputeNdc(aPos * uTransform.z + uTransform.xy, uViewport, uSurfaceTransform);\n"
        "    vColor = aColor;\n"
        "}\n";
    const std::string fragment = header +
        "in vec4 vColor;\n"
        "out vec4 fragColor;\n"
        "void main() { fragColor = vColor; }\n";

    const auto compile = [](GLenum type, const std::string& source) {
        const GLuint shader = glCreateShader(type);
        const char* text = source.c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        return shader;
    };
    const GLuint vs = compile(GL_VERTEX_SHADER, vertex), fs = compile(GL_FRAGMENT_SHADER, fragment);
    m_program = glCreateProgram();
    glAttachShader(m_program, vs);
    glAttachShader(m_program, fs);
    glLinkProgram(m_program);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint linked = 0;
    glGetProgramiv(m_program, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[512];
        glGetProgramInfoLog(m_program, sizeof(log), nullptr, log);
        std::cerr << "[GlFillRenderer] Program link failed: " << log << std::endl;
        Shutdown();
        return false;
    }
    m_locTransform = glGetUniformLocation(m_program, "uTransform");
    m_locViewport = glGetUniformLocation(m_program, "uViewport");
    m_locSurfaceTransform = glGetUniformLocation(m_program, "uSurfaceTransform");

    glGenVertexArrays(1, &m_vao);
    glGenBuffers(1, &m_vbo);
    glGenBuffers(1, &m_ibo);
    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_ibo); // remembered by the vertex array
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(FillVertex),
                          reinterpret_cast<const void*>(offsetof(FillVertex, x)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(FillVertex),
                          reinterpret_cast<const void*>(offsetof(FillVertex, colorRgba)));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void GlFillRenderer::Shutdown() {
    if (m_vbo) glDeleteBuffers(1, &m_vbo);
    if (m_ibo) glDeleteBuffers(1, &m_ibo);
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    if (m_program) glDeleteProgram(m_program);
    m_program = m_vao = m_vbo = m_ibo = 0;
}

void GlFillRenderer::Render(const FillMesh& mesh, const CanvasTransform& transform, int vpWidth, int vpHeight,
                            const float* surfaceTransform) {
    if (!m_program || mesh.indices.empty()) return;
    static constexpr float kIdentity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); // premultiplied, like the capsules
    glUseProgram(m_program);
    glUniform4f(m_locTransform, transform.panX, transform.panY, transform.zoom, 0.0f);
    glUniform2f(m_locViewport, static_cast<float>(vpWidth), static_cast<float>(vpHeight));
    glUniformMatrix4fv(m_locSurfaceTransform, 1, GL_FALSE, surfaceTransform ? surfaceTransform : kIdentity);

    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.vertices.size() * sizeof(FillVertex)),
                 mesh.vertices.data(), GL_STREAM_DRAW);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(mesh.indices.size() * sizeof(uint32_t)),
                 mesh.indices.data(), GL_STREAM_DRAW);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(mesh.indices.size()), GL_UNSIGNED_INT, nullptr);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

} // namespace Folio::Backends
