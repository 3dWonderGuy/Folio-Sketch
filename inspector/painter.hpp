// Puts ink and the UI onto the display. This is the only class that talks to the graphics chip,
// and there are two versions of it, chosen by CMake:
//
//   painter_sdl_gpu.cpp  Computers: Vulkan on Linux, Direct3D 12 on Windows, Metal on a Mac
//   painter_opengl.cpp   Android: OpenGL ES 3, because zero latency is built on it
//
// The ink itself is drawn by folio_backends.
//
// It keeps two pictures as large as the window: Finished holds the paper and the finished ink, and
// Page is a copy of it with the ink that moves on top. Page is the one that is shown.

#ifndef FOLIO_INSPECTOR_PAINTER_HPP_
#define FOLIO_INSPECTOR_PAINTER_HPP_

#include <SDL3/SDL.h>

#include <memory>
#include <vector>

#include "folio_backends/common/gl_capsule_renderer.hpp"  // CanvasTransform, EdgeStyle
#include "folio_sketch.hpp"

struct ImDrawList;

namespace Inspector {

// What a brush leaves to whoever draws its ink
struct Look {
  float opacity = 1.0f;     // Of the stroke as a whole
  float grain = 0.0f;       // How much of the paper's roughness shows
  float grainScale = 1.0f;  // How fine that is, in cells to the mm
  bool unionOverlap = false;
  std::vector<Folio::BrushCoatSpec> coats;

  Look() = default;
  explicit Look(const Folio::Brush& brush)
      : opacity(brush.opacity),
        grain(brush.grain),
        grainScale(brush.grainScale),
        unionOverlap(brush.unionOverlap),
        coats(brush.coats) {}

  [[nodiscard]] Folio::Backends::CapsuleBrush ForRenderer() const {
    return {opacity, grain, grainScale, unionOverlap};
  }
};

class Painter {
 public:
  enum class Picture { Finished, Page };

 private:
  struct Parts;  // Different in the two versions
  std::unique_ptr<Parts> m_parts;

 public:
  // Call it before the window is made. Returns what the window needs.
  static SDL_WindowFlags PrepareWindow();

  Painter();
  ~Painter();
  Painter(const Painter&) = delete;
  Painter& operator=(const Painter&) = delete;

  // Prepares the graphics chip and the UI library, whose context must exist already. If it returns
  // false, SDL_GetError says why.
  bool Start(SDL_Window* window);

  // Which graphics chip draws
  [[nodiscard]] const char* GetChipName() const;

  // ---- The pictures ----

  // Makes them again in this size, in pixels. What they showed is gone.
  void MakePictures(int width, int height);

  // What follows is drawn into this picture, until FinishDrawing
  void StartDrawing(Picture picture, const Folio::Backends::CanvasTransform& transform);
  void Clear(Folio::ColorRgba color);  // Only as the first thing after StartDrawing
  void DrawInk(Folio::Ink ink, const Look& look);
  void DrawFill(Folio::FillMesh mesh);
  void FinishDrawing();

  // Copies this part of Finished to Page. Pixels, counted from the top left corner.
  void CopyToPage(const SDL_Rect& part);

  void SetEdgeStyle(const Folio::Backends::EdgeStyle& edge);
  [[nodiscard]] const Folio::Backends::EdgeStyle& GetEdgeStyle() const;

  // ---- The window ----

  void StartFrame();  // Before ImGui::NewFrame
  // Adds the page to the UI, as large as the window
  void AddPageTo(ImDrawList& list, float width, float height) const;
  void DrawWindow();         // After ImGui::Render
  void ShowWindow();         // Puts it on the display. Waits while the last frame is not shown yet.
  void WaitUntilDrawn();     // To know when the graphics chip is really done

  // For zero latency, which draws with it straight onto the display. Null where that is not
  // possible.
  [[nodiscard]] Folio::Backends::GlCapsuleRenderer* GetFrontRenderer();
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_PAINTER_HPP_
