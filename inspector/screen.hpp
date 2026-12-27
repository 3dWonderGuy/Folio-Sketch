// Draws the page. Only this and live_ink know how ink gets onto the display.
//
// Finished ink is drawn once into a picture, and each frame shows that picture. So writing stays
// just as fast on a full page as on an empty one.
//
// The ink itself is drawn by folio_backends. The UI library only draws the marks on top.

#ifndef FOLIO_INSPECTOR_SCREEN_HPP_
#define FOLIO_INSPECTOR_SCREEN_HPP_

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "folio_backends/common/gl_capsule_renderer.hpp"
#include "folio_backends/common/gl_fill_renderer.hpp"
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

class Screen {
 private:
  // As large as the window
  struct Picture {
    unsigned int texture = 0;
    unsigned int framebuffer = 0;
  };
  Picture m_finished;  // The paper and the finished ink
  Picture m_page;      // The same with the ink that moves: this one is shown
  Folio::Backends::GlCapsuleRenderer m_inkRenderer;
  Folio::Backends::GlFillRenderer m_fillRenderer;

  int m_width = 0;  // Pixels
  int m_height = 0;
  // What m_finished shows
  bool m_isEmpty = true;  // Not even the paper is drawn yet
  std::vector<std::shared_ptr<const PageStroke>> m_inPicture;
  View m_drawnView;

  Folio::ColorRgba m_paper{255, 255, 255, 255};
  bool m_showsInk = true;
  View m_view;                    // Of this frame
  ImDrawList* m_marks = nullptr;  // On top of the ink. Belongs to the UI library.

  // Marks for LiveInk, see StartLiveMarks. Null if marks go in the frame.
  Folio::Ink* m_liveMarks = nullptr;
  enum class Mark { None, Line, Cross, Dot, Ring };
  Mark m_lastMark = Mark::None;
  uint32_t m_lastMarkColor = 0;
  void AddLiveMark(Mark kind, Folio::Point2D from, Folio::Point2D to, double radiusMm,
                   Folio::ColorRgba color);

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

  [[nodiscard]] Folio::FillGeometry MakeFill(const PageStroke& item) const;
  [[nodiscard]] Box FindBox(std::span<const Folio::CapsuleInstance> capsules) const;
  [[nodiscard]] Box FindBox(const Folio::FillMesh& mesh) const;
  [[nodiscard]] static Box Join(const Box& a, const Box& b);
  // The same part in the rows and columns of a picture
  void ToPicture(const Box& box, int& x, int& y, int& width, int& height) const;
  void DrawTo(const Picture& target) const;  // What is drawn from now on goes there
  void DrawFillTo(const Picture& target, const Folio::FillGeometry& fill);
  void DrawInkTo(const Picture& target, const Folio::Ink& ink, const Look& look);
  void DrawFinishedStrokes(const Page& page, const Playback& playback, double nowSec);

 public:
  Screen();
  ~Screen();
  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;

  // The color of the page
  void SetPaper(Folio::ColorRgba color);

  // If off, no strokes are drawn, only marks
  void SetShowsInk(bool showsInk) { m_showsInk = showsInk; }

  [[nodiscard]] Folio::Backends::GlCapsuleRenderer& GetInkRenderer() { return m_inkRenderer; }
  // Which part of the page is shown, in pixels of the picture
  [[nodiscard]] Folio::Backends::CanvasTransform GetTransform() const;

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

  // Until FinishLiveMarks, marks are added to `ink` instead of the frame, for LiveInk. The place
  // and size are the same.
  void StartLiveMarks(Folio::Ink& ink);
  void FinishLiveMarks();

  // The strokes that still move. Returns true if there are any, so that another frame follows.
  bool DrawMovingStrokes(const Page& page, const Playback& playback, double nowSec);

  // Makes the picture of the page. Call it before the frame is drawn.
  void Render(const Page& page, const Playback& playback, double nowSec);
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_SCREEN_HPP_
