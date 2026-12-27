#include "folio_backends/common/gl_program.hpp"

#include "folio_backends/common/log.hpp"

#if defined(__ANDROID__)
#include <GLES3/gl3.h>
#elif defined(_WIN32)
#include "folio_backends/common/gl_loader.hpp"
#else
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>
#endif

namespace Folio::Backends {
namespace {

// Returns 0 if it fails
GLuint CompileShader(const char* part, GLenum type, const std::string& text) {
  const GLuint shader = glCreateShader(type);
  const char* start = text.c_str();
  glShaderSource(shader, 1, &start, nullptr);
  glCompileShader(shader);
  GLint isDone = 0;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &isDone);
  if (isDone) return shader;

  char reason[512] = {};
  glGetShaderInfoLog(shader, sizeof(reason), nullptr, reason);
  Log(LogLevel::Error, part, "a shader does not compile: %s", reason);
  glDeleteShader(shader);
  return 0;
}

}  // namespace

unsigned int MakeProgram(const char* part, const std::string& vertexText,
                         const std::string& fragmentText) {
  const GLuint vertex = CompileShader(part, GL_VERTEX_SHADER, vertexText);
  const GLuint fragment = CompileShader(part, GL_FRAGMENT_SHADER, fragmentText);
  GLuint program = 0;
  if (vertex && fragment) {
    program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    GLint isDone = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &isDone);
    if (!isDone) {
      char reason[512] = {};
      glGetProgramInfoLog(program, sizeof(reason), nullptr, reason);
      Log(LogLevel::Error, part, "the shaders do not work together: %s", reason);
      glDeleteProgram(program);
      program = 0;
    }
  }
  // The program keeps what it needs of them. Deleting 0 does nothing.
  glDeleteShader(vertex);
  glDeleteShader(fragment);
  return program;
}

}  // namespace Folio::Backends
