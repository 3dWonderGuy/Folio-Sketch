// The OpenGL functions: OpenGL ES 3 on Android, OpenGL 3.3 elsewhere. The app uses only what both
// have.

#ifndef FOLIO_INSPECTOR_OPENGL_HPP_
#define FOLIO_INSPECTOR_OPENGL_HPP_

#ifdef __ANDROID__
#include <GLES3/gl3.h>
#else
#define GL_GLEXT_PROTOTYPES  // Declares the framebuffer functions
#include <SDL3/SDL_opengl.h>
#endif

#endif  // FOLIO_INSPECTOR_OPENGL_HPP_
