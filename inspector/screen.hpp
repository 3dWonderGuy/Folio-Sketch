// Draws the page. This is the only part that knows how ink gets onto the display, so it is also the
// only part to change when folio_backends comes in.
//
// Finished ink is drawn once into a picture, and each frame shows that picture. So writing stays
// just as fast on a full page as on an empty one.
//
// See-through ink is first drawn solid on an empty layer, and then the layer is put on the page as
// a whole. Drawn directly, a line would be darker wherever its pieces overlap.
//
// For now it draws with the UI library, which is simple but not exact: coats that should darken or
// brighten what is below just cover it.

#ifndef FOLIO_INSPECTOR_SCREEN_HPP_
#define FOLIO_INSPECTOR_SCREEN_HPP_

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "folio_sketch.hpp"
#include "inspector/page.hpp"
#include "inspector/playback.hpp"
#include "inspector/view.hpp"

struct ImDrawList;
struct ImVec2;

namespace Inspector {

// What a brush leaves to whoever draws its ink
struct Look {
  float opacity = 1.0f;     // Of the stroke as a whole
  float grain = 0.0f;       // How much of the paper's roughness shows
  float grainScale = 1.0f;  // How fine that is, in cells to the mm

  Look() = default;
  explicit Look(const Folio::Brush& brush)
      : opacity(brush.opacity), grain(brush.grain), grainScale(brush.grainScale) {}
};

class Screen {
 private:
  // As large as the window
  struct Picture {
    unsigned int texture = 0;
    unsigned int framebuffer = 0;
  };
  Picture m_finished;               // The paper and the finished ink
  Picture m_page;                   // The same with the ink that moves: this one is shown
  Picture m_stroke;                 // Layer for a see-through stroke
  Picture m_coat;                   // Layer for a see-through coat of it
  unsigned int m_paperTexture = 0;  // See paper.hpp.
  int m_width = 0;                  // Pixels
  int m_height = 0;
  // What m_finished shows
  bool m_isEmpty = true;  // Not even the paper is drawn yet
  std::vector<std::shared_ptr<const PageStroke>> m_inPicture;
  View m_drawnView;

  Folio::ColorRgba m_paper{255, 255, 255, 255};
  bool m_showsInk = true;
  View m_view;                    // Of this frame
  ImDrawList* m_marks = nullptr;  // On top of the ink. Belongs to the UI library.

  struct MovingInk {
    Folio::FillGeometry fill;  // Below the ink
    Folio::Ink ink;
    Look look;
  };
  std::vector<MovingInk> m_moving;  // Of this frame

  // A part of the window, pixels. Empty if x1 is not more than x0, or y1 not more than y0.
  struct Box {
    float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
    [[nodiscard]] bool IsEmpty() const { return x0 >= x1 || y0 >= y1; }
  };
  Box m_changed;  // Where m_page differs from m_finished. Only this is copied again.

  [[nodiscard]] ImVec2 Place(Folio::Point2D p) const;  // In the window, pixels
  void MakePictures(int width, int height);
  void DeletePictures();
  void MakePaperTexture();

  void AddCapsules(ImDrawList& list, std::span<const Folio::CapsuleInstance> capsules,
                   bool solid) const;
  void AddFill(ImDrawList& list, const Picture& target, const Folio::FillGeometry& fill) const;
  [[nodiscard]] Folio::FillGeometry MakeFill(const PageStroke& item) const;
  [[nodiscard]] Box FindBox(std::span<const Folio::CapsuleInstance> capsules) const;
  [[nodiscard]] Box FindBox(const Folio::FillMesh& mesh) const;
  [[nodiscard]] static Box Join(const Box& a, const Box& b);
  // The same part in the rows and columns of a picture
  void ToPicture(const Box& box, int& x, int& y, int& width, int& height) const;
  void ClearLayer(const Picture& layer, const Box& box) const;
  void AddLayer(ImDrawList& list, const Picture& layer, const Box& box, float opacity) const;
  void RoughenLayer(ImDrawList& list, const Box& box, const Look& look) const;
  void StartList(ImDrawList& list) const;
  void Send(ImDrawList& list, const Picture& target) const;  // Draws it, and empties it
  void DrawCoats(ImDrawList& list, const Picture& target, const Folio::Ink& ink,
                 const Look& look) const;
  void DrawInkTo(ImDrawList& list, const Picture& target, const Folio::Ink& ink,
                 const Look& look) const;
  void DrawFinishedStrokes(const Page& page, const Playback& playback, double nowSec);

 public:
  Screen() = default;
  ~Screen();
  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;

  // The color of the page
  void SetPaper(Folio::ColorRgba color);

  // If off, no strokes are drawn, only marks
  void SetShowsInk(bool showsInk) { m_showsInk = showsInk; }

  // Starts a frame. Everything drawn after it lies on top of the finished ink.
  void Begin(const View& view);
  void DrawInk(Folio::Ink ink, const Look& look = {});
  void DrawFill(Folio::FillGeometry fill);

  // How wide the soft edge of a fill should be, mm: one pixel
  [[nodiscard]] double GetSoftEdgeMm() const { return 1.0 / m_view.Scale(); }

  // Marks. Rings are as large as they are on the page; dots and lines keep their size in pixels.
  void DrawRing(Folio::Point2D center, double radiusMm, Folio::ColorRgba color);
  void DrawDot(Folio::Point2D center, float radiusPx, Folio::ColorRgba color);
  void DrawCross(Folio::Point2D center, float radiusPx, Folio::ColorRgba color);
  void DrawLine(Folio::Point2D from, Folio::Point2D to, Folio::ColorRgba color);

  // The strokes that still move. Returns true if there are any, so that another frame follows.
  bool DrawMovingStrokes(const Page& page, const Playback& playback, double nowSec);

  // Makes the picture of the page. Call it after ImGui::Render, and before that is drawn.
  void Render(const Page& page, const Playback& playback, double nowSec);
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_SCREEN_HPP_
