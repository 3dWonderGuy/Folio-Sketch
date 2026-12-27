// Makes the programs that run on the graphics chip. Used by all OpenGL renderers here.

#ifndef FOLIO_BACKENDS_COMMON_GL_PROGRAM_HPP_
#define FOLIO_BACKENDS_COMMON_GL_PROGRAM_HPP_

#include <string>

namespace Folio::Backends {

// The first lines of every shader: OpenGL ES 3.0 on Android, OpenGL 3.3 elsewhere
#if defined(__ANDROID__)
inline constexpr const char* kShaderVersion = "#version 300 es\nprecision highp float;\n";
#else
inline constexpr const char* kShaderVersion = "#version 330 core\n";
#endif

// Makes a program of a vertex shader, which says where corners go on the screen, and a fragment
// shader, which gives each pixel its color. Returns 0 if that fails, and the log says why. `part`
// is the renderer, for the log.
unsigned int MakeProgram(const char* part, const std::string& vertexText,
                         const std::string& fragmentText);

}  // namespace Folio::Backends

#endif  // FOLIO_BACKENDS_COMMON_GL_PROGRAM_HPP_
