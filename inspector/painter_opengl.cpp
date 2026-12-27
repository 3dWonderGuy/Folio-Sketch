// Painter for Android, see painter.hpp. It uses OpenGL ES 3.

#include <GLES3/gl3.h>
#include <backends/imgui_impl_opengl3.h>
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>

#include "folio_backends/common/gl_fill_renderer.hpp"
#include "inspector/painter.hpp"

namespace Inspector {
namespace {

// The pictures have their first row at the bottom, as is usual in OpenGL. On Android the renderers
// put it at the top, as the screen does, so it is turned over.
constexpr float kPictureTurn[16] = {1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

struct GlPicture {
  GLuint texture = 0;
  GLuint framebuffer = 0;
};

}  // namespace

struct Painter::Parts {
  SDL_Window* window = nullptr;
  SDL_GLContext context = nullptr;
  bool hasUi = false;
  std::unique_ptr<Folio::Backends::GlCapsuleRenderer> inkRenderer =
      std::make_unique<Folio::Backends::GlCapsuleRenderer>();
  std::unique_ptr<Folio::Backends::GlFillRenderer> fillRenderer =
      std::make_unique<Folio::Backends::GlFillRenderer>();

  GlPicture finished, page;
  int width = 0;
  int height = 0;
  const GlPicture* target = nullptr;
  Folio::Backends::CanvasTransform transform;

  ~Parts();
  void DeletePictures();
  // The renderers may leave another target behind, so it is set before every call
  void DrawToTarget() const;
};

Painter::Parts::~Parts() {
  if (!context) return;
  DeletePictures();
  inkRenderer.reset();
  fillRenderer.reset();
  if (hasUi) {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
  }
  SDL_GL_DestroyContext(context);
}

void Painter::Parts::DeletePictures() {
  for (GlPicture* picture : {&finished, &page}) {
    glDeleteFramebuffers(1, &picture->framebuffer);
    glDeleteTextures(1, &picture->texture);
    *picture = {};
  }
}

void Painter::Parts::DrawToTarget() const {
  glBindFramebuffer(GL_FRAMEBUFFER, target->framebuffer);
  glViewport(0, 0, width, height);
}

SDL_WindowFlags Painter::PrepareWindow() {
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  return SDL_WINDOW_OPENGL;
}

Painter::Painter() : m_parts(std::make_unique<Parts>()) {}

Painter::~Painter() = default;

bool Painter::Start(SDL_Window* window) {
  Parts& p = *m_parts;
  p.window = window;
  p.context = SDL_GL_CreateContext(window);
  if (!p.context) return false;
  SDL_GL_SetSwapInterval(1);
  // If one of them cannot start, its log says why, and it draws nothing
  p.inkRenderer->Init();
  p.fillRenderer->Init();
  ImGui_ImplSDL3_InitForOpenGL(window, p.context);
  ImGui_ImplOpenGL3_Init("#version 300 es");
  p.hasUi = true;
  return true;
}

const char* Painter::GetChipName() const {
  const auto* name = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
  return name ? name : "unknown";
}

// -------------------------------------------------------------------------------------------------
// The pictures
// -------------------------------------------------------------------------------------------------

void Painter::MakePictures(int width, int height) {
  Parts& p = *m_parts;
  p.DeletePictures();
  p.width = width;
  p.height = height;

  GLint textureBefore = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &textureBefore);
  for (GlPicture* picture : {&p.finished, &p.page}) {
    glGenTextures(1, &picture->texture);
    glBindTexture(GL_TEXTURE_2D, picture->texture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glGenFramebuffers(1, &picture->framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, picture->framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, picture->texture,
                           0);
  }
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(textureBefore));
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Painter::StartDrawing(Picture picture, const Folio::Backends::CanvasTransform& transform) {
  m_parts->target = picture == Picture::Finished ? &m_parts->finished : &m_parts->page;
  m_parts->transform = transform;
}

void Painter::Clear(Folio::ColorRgba color) {
  m_parts->DrawToTarget();
  glClearColor(color.r / 255.0f, color.g / 255.0f, color.b / 255.0f, 1.0f);
  glClear(GL_COLOR_BUFFER_BIT);
}

void Painter::DrawInk(Folio::Ink ink, const Look& look) {
  Parts& p = *m_parts;
  p.DrawToTarget();
  p.inkRenderer->Render(ink.capsules, ink.coatEnds, p.transform, p.width, p.height,
                        look.ForRenderer(), look.coats, kPictureTurn);
}

void Painter::DrawFill(Folio::FillMesh mesh) {
  Parts& p = *m_parts;
  if (mesh.indices.empty()) return;
  p.DrawToTarget();
  p.fillRenderer->Render(mesh, p.transform, p.width, p.height, kPictureTurn);
}

void Painter::FinishDrawing() { glBindFramebuffer(GL_FRAMEBUFFER, 0); }

void Painter::CopyToPage(const SDL_Rect& part) {
  const Parts& p = *m_parts;
  const int x0 = part.x, x1 = part.x + part.w;
  // OpenGL counts rows from the bottom
  const int y0 = p.height - part.y - part.h, y1 = p.height - part.y;
  glBindFramebuffer(GL_READ_FRAMEBUFFER, p.finished.framebuffer);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, p.page.framebuffer);
  glBlitFramebuffer(x0, y0, x1, y1, x0, y0, x1, y1, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Painter::SetEdgeStyle(const Folio::Backends::EdgeStyle& edge) {
  m_parts->inkRenderer->SetEdgeStyle(edge);
}

const Folio::Backends::EdgeStyle& Painter::GetEdgeStyle() const {
  return m_parts->inkRenderer->GetEdgeStyle();
}

// -------------------------------------------------------------------------------------------------
// The window
// -------------------------------------------------------------------------------------------------

void Painter::StartFrame() {
  ImGui_ImplOpenGL3_NewFrame();
  ImGui_ImplSDL3_NewFrame();
}

void Painter::AddPageTo(ImDrawList& list, float width, float height) const {
  // OpenGL counts rows from the bottom, so the picture is turned over
  list.AddImage(static_cast<ImTextureID>(m_parts->page.texture), {0.0f, 0.0f}, {width, height},
                {0.0f, 1.0f}, {1.0f, 0.0f});
}

void Painter::DrawWindow() {
  int width = 0, height = 0;
  SDL_GetWindowSizeInPixels(m_parts->window, &width, &height);
  glViewport(0, 0, width, height);
  ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void Painter::ShowWindow() { SDL_GL_SwapWindow(m_parts->window); }

void Painter::WaitUntilDrawn() { glFinish(); }

Folio::Backends::GlCapsuleRenderer* Painter::GetFrontRenderer() {
  return m_parts->inkRenderer.get();
}

}  // namespace Inspector
