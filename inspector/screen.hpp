// Decides what is drawn of the page, and when. Painter then draws it.
//
// Finished ink is drawn once into a picture, and each frame shows that picture. So writing stays
// just as fast on a full page as on an empty one.
//
// The marks on top of the ink are drawn by the UI library.

#ifndef FOLIO_INSPECTOR_SCREEN_HPP_
#define FOLIO_INSPECTOR_SCREEN_HPP_

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include "folio_sketch.hpp"
#include "inspector/page.hpp"
#include "inspector/painter.hpp"
#include "inspector/playback.hpp"
#include "inspector/view.hpp"

struct ImDrawList;
struct ImVec2;

namespace Inspector {

class Screen {
 private:
  Painter& m_painter;

  int m_width = 0;  // Of the pictures, pixels
  int m_height = 0;
  // What the picture of the finished ink shows
  bool m_isEmpty = true;  // Not even the paper is drawn yet
  std::vector<std::shared_ptr<const PageStroke>> m_inPicture;
  View m_drawnView;

  Folio::ColorRgba m_paper{255, 255, 255, 255};
  bool m_showsInk = true;
  Folio::InkingConfig m_drawSettings;  // Only its curve smoothing differs from the defaults
  double m_detailErrorPx = Folio::DrawDetail{}.maxErrorPx;  // Zoomed out. 0 = every detail
  View m_view;                         // Of this frame
  ImDrawList* m_marks = nullptr;       // On top of the ink. Belongs to the UI library.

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
  Box m_changed;  // Where the two pictures differ. Only this is copied again.

  [[nodiscard]] ImVec2 Place(Folio::Point2D p) const;  // In the window, pixels
  void MakePictures(int width, int height);

  [[nodiscard]] Folio::FillGeometry MakeFill(const PageStroke& item) const;
  [[nodiscard]] Box FindBox(std::span<const Folio::CapsuleInstance> capsules) const;
  [[nodiscard]] Box FindBox(const Folio::FillMesh& mesh) const;
  [[nodiscard]] static Box Join(const Box& a, const Box& b);
  // The same part in the rows and columns of a picture
  [[nodiscard]] SDL_Rect ToPicture(const Box& box) const;
  void PaintFill(Folio::FillGeometry fill);
  void DrawFinishedStrokes(const Page& page, const Playback& playback, double nowSec);

 public:
  explicit Screen(Painter& painter) : m_painter(painter) {}
  Screen(const Screen&) = delete;
  Screen& operator=(const Screen&) = delete;

  // The color of the page
  void SetPaper(Folio::ColorRgba color);

  // If off, no strokes are drawn, only marks
  void SetShowsInk(bool showsInk) { m_showsInk = showsInk; }

  // How finished strokes are drawn: with straight pieces or a curve
  void SetCurveSmoothing(bool isOn, float maxTurnDeg);

  // Zoomed out, finished ink may be off by this much to be drawn faster. 0 draws every detail.
  void SetDetailError(double errorPx);
  [[nodiscard]] double GetDetailError() const { return m_detailErrorPx; }

  [[nodiscard]] Painter& GetPainter() const { return m_painter; }
  // Which part of the page is shown, in pixels of the picture
  [[nodiscard]] Folio::Backends::CanvasTransform GetTransform() const;

  // Starts a frame. Everything drawn after it lies on top of the finished ink.
  void Begin(const View& view);
  void DrawInk(Folio::Ink ink, const Look& look = {});
  void DrawFill(Folio::FillGeometry fill);

  // How all ink looks at its edge. Fills only use the soft edge.
  void SetEdgeStyle(const Folio::Backends::EdgeStyle& edge);
  [[nodiscard]] const Folio::Backends::EdgeStyle& GetEdgeStyle() const {
    return m_painter.GetEdgeStyle();
  }
  [[nodiscard]] double GetSoftEdgeMm() const { return GetEdgeStyle().softEdgePx / m_view.Scale(); }
  [[nodiscard]] const View& GetView() const { return m_view; }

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
