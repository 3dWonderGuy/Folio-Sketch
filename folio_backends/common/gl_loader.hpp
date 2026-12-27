#pragma once
/**
 * =========================================================================================
 * @file folio_backends/common/gl_loader.hpp
 * @brief Dynamic OpenGL Extension Function Loader for Windows and Desktop Platforms
 * =========================================================================================
 *
 * Windows opengl32.dll only statically exports OpenGL 1.1 symbols. Modern OpenGL 2.0+
 * and 3.0+ core functions (VBOs, VAOs, Shaders, Framebuffers, Instancing, etc.) must be
 * resolved dynamically at runtime via SDL_GL_GetProcAddress. On Android/GLES3, symbols
 * are exported directly by libGLESv3.so.
 */

#if defined(__ANDROID__)
#include <GLES3/gl3.h>
#elif defined(_WIN32)
// On Windows, opengl32.dll only exports OpenGL 1.1 statically.
// Do NOT define GL_GLEXT_PROTOTYPES on Windows; modern GL functions are loaded dynamically via SDL_GL_GetProcAddress.
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_opengl_glext.h>
#else
// On Linux/macOS, desktop GL libraries export modern functions directly.
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_opengl_glext.h>
#endif

#if defined(_WIN32)

namespace Folio::Backends {

struct GlFuncs {
    PFNGLBINDBUFFERPROC glBindBuffer = nullptr;
    PFNGLDELETEBUFFERSPROC glDeleteBuffers = nullptr;
    PFNGLGENBUFFERSPROC glGenBuffers = nullptr;
    PFNGLBUFFERDATAPROC glBufferData = nullptr;
    PFNGLBUFFERSUBDATAPROC glBufferSubData = nullptr;
    PFNGLSTENCILOPSEPARATEPROC glStencilOpSeparate = nullptr;
    PFNGLATTACHSHADERPROC glAttachShader = nullptr;
    PFNGLCOMPILESHADERPROC glCompileShader = nullptr;
    PFNGLCREATEPROGRAMPROC glCreateProgram = nullptr;
    PFNGLCREATESHADERPROC glCreateShader = nullptr;
    PFNGLDELETEPROGRAMPROC glDeleteProgram = nullptr;
    PFNGLDELETESHADERPROC glDeleteShader = nullptr;
    PFNGLENABLEVERTEXATTRIBARRAYPROC glEnableVertexAttribArray = nullptr;
    PFNGLGETPROGRAMIVPROC glGetProgramiv = nullptr;
    PFNGLGETPROGRAMINFOLOGPROC glGetProgramInfoLog = nullptr;
    PFNGLGETSHADERIVPROC glGetShaderiv = nullptr;
    PFNGLGETSHADERINFOLOGPROC glGetShaderInfoLog = nullptr;
    PFNGLGETUNIFORMLOCATIONPROC glGetUniformLocation = nullptr;
    PFNGLLINKPROGRAMPROC glLinkProgram = nullptr;
    PFNGLSHADERSOURCEPROC glShaderSource = nullptr;
    PFNGLUSEPROGRAMPROC glUseProgram = nullptr;
    PFNGLUNIFORM1FPROC glUniform1f = nullptr;
    PFNGLUNIFORM1IPROC glUniform1i = nullptr;
    PFNGLUNIFORM2FPROC glUniform2f = nullptr;
    PFNGLUNIFORM4FPROC glUniform4f = nullptr;
    PFNGLVERTEXATTRIBPOINTERPROC glVertexAttribPointer = nullptr;
    PFNGLBINDVERTEXARRAYPROC glBindVertexArray = nullptr;
    PFNGLDELETEVERTEXARRAYSPROC glDeleteVertexArrays = nullptr;
    PFNGLGENVERTEXARRAYSPROC glGenVertexArrays = nullptr;
    PFNGLBLENDEQUATIONPROC glBlendEquation = nullptr;
    PFNGLACTIVETEXTUREPROC glActiveTexture = nullptr;
    PFNGLBINDFRAMEBUFFERPROC glBindFramebuffer = nullptr;
    PFNGLBLITFRAMEBUFFERPROC glBlitFramebuffer = nullptr;
    PFNGLDELETEFRAMEBUFFERSPROC glDeleteFramebuffers = nullptr;
    PFNGLGENFRAMEBUFFERSPROC glGenFramebuffers = nullptr;
    PFNGLFRAMEBUFFERTEXTURE2DPROC glFramebufferTexture2D = nullptr;
    PFNGLDRAWARRAYSINSTANCEDPROC glDrawArraysInstanced = nullptr;
    PFNGLVERTEXATTRIBDIVISORPROC glVertexAttribDivisor = nullptr;
    PFNGLUNIFORMMATRIX4FVPROC glUniformMatrix4fv = nullptr;
};

extern GlFuncs g_gl;

bool InitGlLoader();

} // namespace Folio::Backends

// Macro redirections for transparent drop-in OpenGL extension calls on Windows
#define glBindBuffer                  (::Folio::Backends::g_gl.glBindBuffer)
#define glDeleteBuffers               (::Folio::Backends::g_gl.glDeleteBuffers)
#define glGenBuffers                  (::Folio::Backends::g_gl.glGenBuffers)
#define glBufferData                  (::Folio::Backends::g_gl.glBufferData)
#define glBufferSubData               (::Folio::Backends::g_gl.glBufferSubData)
#define glStencilOpSeparate           (::Folio::Backends::g_gl.glStencilOpSeparate)
#define glAttachShader                (::Folio::Backends::g_gl.glAttachShader)
#define glCompileShader               (::Folio::Backends::g_gl.glCompileShader)
#define glCreateProgram               (::Folio::Backends::g_gl.glCreateProgram)
#define glCreateShader                (::Folio::Backends::g_gl.glCreateShader)
#define glDeleteProgram               (::Folio::Backends::g_gl.glDeleteProgram)
#define glDeleteShader                (::Folio::Backends::g_gl.glDeleteShader)
#define glEnableVertexAttribArray     (::Folio::Backends::g_gl.glEnableVertexAttribArray)
#define glGetProgramiv                (::Folio::Backends::g_gl.glGetProgramiv)
#define glGetProgramInfoLog           (::Folio::Backends::g_gl.glGetProgramInfoLog)
#define glGetShaderiv                 (::Folio::Backends::g_gl.glGetShaderiv)
#define glGetShaderInfoLog            (::Folio::Backends::g_gl.glGetShaderInfoLog)
#define glGetUniformLocation          (::Folio::Backends::g_gl.glGetUniformLocation)
#define glLinkProgram                 (::Folio::Backends::g_gl.glLinkProgram)
#define glShaderSource                (::Folio::Backends::g_gl.glShaderSource)
#define glUseProgram                  (::Folio::Backends::g_gl.glUseProgram)
#define glUniform1f                   (::Folio::Backends::g_gl.glUniform1f)
#define glUniform1i                   (::Folio::Backends::g_gl.glUniform1i)
#define glUniform2f                   (::Folio::Backends::g_gl.glUniform2f)
#define glUniform4f                   (::Folio::Backends::g_gl.glUniform4f)
#define glVertexAttribPointer         (::Folio::Backends::g_gl.glVertexAttribPointer)
#define glBindVertexArray             (::Folio::Backends::g_gl.glBindVertexArray)
#define glDeleteVertexArrays          (::Folio::Backends::g_gl.glDeleteVertexArrays)
#define glGenVertexArrays             (::Folio::Backends::g_gl.glGenVertexArrays)
#define glBlendEquation               (::Folio::Backends::g_gl.glBlendEquation)
#define glActiveTexture               (::Folio::Backends::g_gl.glActiveTexture)
#define glBindFramebuffer             (::Folio::Backends::g_gl.glBindFramebuffer)
#define glBlitFramebuffer             (::Folio::Backends::g_gl.glBlitFramebuffer)
#define glDeleteFramebuffers          (::Folio::Backends::g_gl.glDeleteFramebuffers)
#define glGenFramebuffers             (::Folio::Backends::g_gl.glGenFramebuffers)
#define glFramebufferTexture2D        (::Folio::Backends::g_gl.glFramebufferTexture2D)
#define glDrawArraysInstanced         (::Folio::Backends::g_gl.glDrawArraysInstanced)
#define glVertexAttribDivisor         (::Folio::Backends::g_gl.glVertexAttribDivisor)
#define glUniformMatrix4fv            (::Folio::Backends::g_gl.glUniformMatrix4fv)

#else

namespace Folio::Backends {
inline bool InitGlLoader() { return true; }
} // namespace Folio::Backends

#endif
