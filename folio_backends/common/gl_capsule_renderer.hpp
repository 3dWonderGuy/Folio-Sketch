// Draws ink with OpenGL: version 3.3 on the desktop, OpenGL ES 3.0 on Android.
//
//   Folio::Backends::GlCapsuleRenderer renderer;
//   renderer.Init();                                         // Once, with a current OpenGL context
//   Folio::Ink ink = Folio::Draw(stroke);
//   renderer.Render(ink.capsules, ink.coatEnds, view, widthPx, heightPx, look, brush.coats);
//
// It draws on whatever framebuffer is bound, on top of what is already there. Finished and live ink
// are drawn the same way.
//
// How it works: for each capsule the graphics chip draws one rectangle, a little larger than the
// capsule. For each pixel in it, a shader measures how far the pixel is from the line in the
// middle. Nearer than the radius is ink. Right at the edge the ink fades over two pixels, so it is
// smooth at any zoom, and there are no triangles or pictures to make first.

#ifndef FOLIO_BACKENDS_COMMON_GL_CAPSULE_RENDERER_HPP_
#define FOLIO_BACKENDS_COMMON_GL_CAPSULE_RENDERER_HPP_

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include "engine/brush/brush.hpp"
#include "pipelines/capsule/ink_capsule.hpp"

namespace Folio::Backends {

// Which part of the page is shown: pixel = mm * zoom + pan
struct CanvasTransform {
  float panX = 0.0f;  // Where the corner of the page is in the window, pixels
  float panY = 0.0f;
  float zoom = 1.0f;  // Pixels per mm

  constexpr CanvasTransform() = default;
  constexpr CanvasTransform(float panX, float panY, float zoom)
      : panX(panX), panY(panY), zoom(zoom) {}
};

// How the ink of one stroke is put on the page. Copy the values from the Brush with the same names.
struct CapsuleBrush {
  float opacity = 1.0f;       // Of the stroke as a whole, such as 0.35 for a highlighter
  float grain = 0.0f;         // How much of the paper's roughness shows, 0 to 1
  float grainScale = 1.5f;    // How fine that is, in cells to the mm
  bool unionOverlap = false;  // See-through ink does not get darker where the stroke crosses itself
  // How it mixes with what is below. Only for ink without coats: each coat has its own.
  CoatBlendMode blend = CoatBlendMode::Normal;

  // The next two are for the lead of a pencil, and follow from the coat: no need to set them.
  bool addsUp = false;    // Ink on ink gets darker, also within the stroke
  float softness = 0.0f;  // How much of the capsule fades out toward its edge, 0 to 1
};

// How ink looks at its edge, and when it is very thin. All in pixels of the screen, so it is the
// same at every zoom.
struct EdgeStyle {
  // Over how many pixels the edge fades, 0.5 to 4. Less is sharper, but slanted lines get stair
  // steps.
  float softEdgePx = 2.0f;
  // Ink is never drawn thinner than this, 0 to 3. A thinner line would hit some pixels and miss
  // others, and look broken. 0 always draws the true width.
  float thinnestPx = 2.5f;
  // Such a line gets paler instead, down to this share of its opacity, 0 to 1. 1 never gets paler,
  // which makes a page full of writing dark when it is zoomed far out.
  float palest = 0.55f;

  // How far ink can reach outside its true width
  [[nodiscard]] constexpr float GetMarginPx() const { return 0.5f * (softEdgePx + thinnestPx); }
};

struct CoatDraw;  // See coat_plan.hpp

// Not thread safe. Use it, and destroy it, where its OpenGL context is current.
class GlCapsuleRenderer {
 private:
  // A part of a framebuffer in pixels, counted from the bottom left as OpenGL does
  struct Box {
    int x = 0, y = 0, width = 0, height = 0;
    [[nodiscard]] bool IsEmpty() const { return width <= 0 || height <= 0; }
  };

  // Everything that stays the same during one call of Render
  struct Target {
    CanvasTransform view;
    int widthPx = 0, heightPx = 0;
    const float* surfaceTransform = nullptr;
  };

  // Draws the capsules
  unsigned int m_program = 0;
  int m_viewPlace = -1;  // Where the shader expects each value
  int m_sizePlace = -1;
  int m_grainPlace = -1;
  int m_softnessPlace = -1;
  int m_thinPlace = -1;
  int m_surfacePlace = -1;

  unsigned int m_layout = 0;     // What the bytes in the two buffers mean
  unsigned int m_rectangle = 0;  // The corners of one rectangle, used for all capsules
  unsigned int m_capsules = 0;   // The capsules of this call. Grows, and is then used again.
  size_t m_capacity = 0;         // How many fit in m_capsules

  // For all ink of one color: a picture as large as the window, and the shader that puts it on the
  // page
  unsigned int m_layerProgram = 0;
  int m_layerPicturePlace = -1;
  int m_layerOpacityPlace = -1;
  unsigned int m_layerLayout = 0;
  unsigned int m_layer = 0;  // The framebuffer
  unsigned int m_layerPicture = 0;
  int m_layerWidth = 0;
  int m_layerHeight = 0;

  EdgeStyle m_edge;

  std::vector<CoatDraw> m_plan;  // Kept so that its memory is used again

  void Upload(std::span<const CapsuleInstance> capsules);
  void PrepareLayer(int width, int height);
  void DrawCapsules(const Target& target, const CoatDraw& coat) const;
  void DrawThroughLayer(const Target& target, const CoatDraw& coat,
                        std::span<const CapsuleInstance> capsules);
  [[nodiscard]] Box FindBox(const Target& target, std::span<const CapsuleInstance> capsules,
                            int widthPx, int heightPx) const;

 public:
  GlCapsuleRenderer();
  ~GlCapsuleRenderer();
  GlCapsuleRenderer(const GlCapsuleRenderer&) = delete;
  GlCapsuleRenderer& operator=(const GlCapsuleRenderer&) = delete;

  // Prepares the graphics chip. Returns false if it cannot draw ink; the log then says why.
  bool Init();
  // Gives everything back. Init may be called again afterwards.
  void Shutdown();

  // For everything drawn from now on. Values outside their range are moved into it.
  void SetEdgeStyle(const EdgeStyle& edge);
  [[nodiscard]] const EdgeStyle& GetEdgeStyle() const { return m_edge; }

  // Draws one stroke.
  //
  // coatEnds, coats   Where each coat ends in `capsules`, and Brush::coats for how each one mixes
  //                   with the page. Both may be empty, for a plain line.
  // widthPx, heightPx The size of the page view, the same as the OpenGL viewport.
  // surfaceTransform  Only for a tablet that is held turned: the 4 x 4 matrix, by column, that
  //                   Android gives for its screen. Null means not turned.
  //
  // If the scissor test is on, nothing outside the scissor box changes. Afterwards the framebuffer,
  // viewport and scissor box are as they were. Blending stays on, set for colors that are already
  // multiplied by their opacity.
  void Render(std::span<const CapsuleInstance> capsules, std::span<const uint32_t> coatEnds,
              const CanvasTransform& view, int widthPx, int heightPx,
              const CapsuleBrush& brush = {}, std::span<const BrushCoatSpec> coats = {},
              const float* surfaceTransform = nullptr);
};

}  // namespace Folio::Backends

#endif  // FOLIO_BACKENDS_COMMON_GL_CAPSULE_RENDERER_HPP_
