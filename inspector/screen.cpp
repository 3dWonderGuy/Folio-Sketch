#include "inspector/screen.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <utility>

namespace Inspector {
namespace {

// Ink that several strokes can be drawn with in one go, because nothing in it needs a layer
bool IsPlain(const Folio::Ink& ink, const Look& look) {
  return look.opacity >= 1.0f && look.grain <= 0.0f && !look.unionOverlap && look.coats.empty() &&
         std::none_of(ink.capsules.begin(), ink.capsules.end(),
                      [](const Folio::CapsuleInstance& c) {
                        return (c.colorRgba >> 24) < 255 || (c.colorRgbaEnd >> 24) < 255;
                      });
}

bool IsVisible(const Folio::BoundingBox2D& box, const View& view, ImVec2 size) {
  const Folio::Point2D end = view.ToPage(size.x, size.y);
  return box.x1 > view.corner.x && box.x0 < end.x && box.y1 > view.corner.y && box.y0 < end.y;
}

}  // namespace

// -------------------------------------------------------------------------------------------------
// Pictures
// -------------------------------------------------------------------------------------------------

void Screen::MakePictures(int width, int height) {
  m_painter.MakePictures(width, height);
  m_width = width;
  m_height = height;
  m_inPicture.clear();
  m_isEmpty = true;
  m_changed = {};
}

void Screen::SetPaper(Folio::ColorRgba color) {
  m_paper = color;
  m_isEmpty = true;
}

void Screen::SetCurveSmoothing(bool isOn, float maxTurnDeg) {
  auto& post = m_drawSettings.postProcessing;
  if (isOn == post.enableCurveSmoothing && maxTurnDeg == post.curveSmoothingMaxTurnDeg) return;
  post.enableCurveSmoothing = isOn;
  post.curveSmoothingMaxTurnDeg = maxTurnDeg;
  m_isEmpty = true;  // Draw the whole page again
}

void Screen::SetDetailError(double errorPx) {
  m_detailErrorPx = errorPx;
  m_isEmpty = true;
}

void Screen::SetEdgeStyle(const Folio::Backends::EdgeStyle& edge) {
  m_painter.SetEdgeStyle(edge);
  m_isEmpty = true;
}

void Screen::Begin(const View& view) {
  const ImGuiIO& io = ImGui::GetIO();
  const int width = std::max(1, static_cast<int>(io.DisplaySize.x * io.DisplayFramebufferScale.x));
  const int height = std::max(1, static_cast<int>(io.DisplaySize.y * io.DisplayFramebufferScale.y));
  if (width != m_width || height != m_height) MakePictures(width, height);

  m_view = view;
  m_moving.clear();
  m_marks = ImGui::GetBackgroundDrawList();
  m_painter.AddPageTo(*m_marks, io.DisplaySize.x, io.DisplaySize.y);
}

// -------------------------------------------------------------------------------------------------
// Ink
// -------------------------------------------------------------------------------------------------

Folio::Backends::CanvasTransform Screen::GetTransform() const {
  const float columns = ImGui::GetIO().DisplayFramebufferScale.x;  // Pixels for each of the window
  const double scale = m_view.Scale() * columns;
  return {static_cast<float>(-m_view.corner.x * scale),
          static_cast<float>(-m_view.corner.y * scale), static_cast<float>(scale)};
}

void Screen::PaintFill(Folio::FillGeometry fill) {
  m_painter.DrawFill(std::move(fill.mesh));
  if (fill.lines.empty()) return;
  Look look;
  look.opacity = fill.lineOpacity;
  m_painter.DrawInk({std::move(fill.lines), {}}, look);
}

Folio::FillGeometry Screen::MakeFill(const PageStroke& item) const {
  if (item.fill.type == Folio::InfillType::None) return {};
  return Folio::Fill(item.stroke.shape, item.fill, GetSoftEdgeMm());
}

Screen::Box Screen::Join(const Box& a, const Box& b) {
  if (a.IsEmpty()) return b;
  if (b.IsEmpty()) return a;
  return {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
}

Screen::Box Screen::FindBox(const Folio::FillMesh& mesh) const {
  const ImVec2 window = ImGui::GetIO().DisplaySize;
  Box box{window.x, window.y, 0.0f, 0.0f};
  for (const Folio::FillVertex& v : mesh.vertices) {
    const ImVec2 p = Place({v.x, v.y});
    box = {std::min(box.x0, p.x), std::min(box.y0, p.y), std::max(box.x1, p.x),
           std::max(box.y1, p.y)};
  }
  return {std::floor(std::max(box.x0 - 1.0f, 0.0f)), std::floor(std::max(box.y0 - 1.0f, 0.0f)),
          std::ceil(std::min(box.x1 + 1.0f, window.x)),
          std::ceil(std::min(box.y1 + 1.0f, window.y))};
}

// The part of the window that the capsules cover, in whole pixels
Screen::Box Screen::FindBox(std::span<const Folio::CapsuleInstance> capsules) const {
  const ImVec2 window = ImGui::GetIO().DisplaySize;
  const float margin = GetEdgeStyle().GetMarginPx();
  Box box{window.x, window.y, 0.0f, 0.0f};
  for (const Folio::CapsuleInstance& c : capsules) {
    const float radius =
        static_cast<float>(std::max(c.radii.x, c.radii.y) * m_view.Scale()) + margin;
    for (const Folio::CapsuleVec2& end : {c.pointA, c.pointB}) {
      const ImVec2 p = Place({end.x, end.y});
      box = {std::min(box.x0, p.x - radius), std::min(box.y0, p.y - radius),
             std::max(box.x1, p.x + radius), std::max(box.y1, p.y + radius)};
    }
  }
  return {std::floor(std::max(box.x0, 0.0f)), std::floor(std::max(box.y0, 0.0f)),
          std::ceil(std::min(box.x1, window.x)), std::ceil(std::min(box.y1, window.y))};
}

SDL_Rect Screen::ToPicture(const Box& box) const {
  const ImVec2 window = ImGui::GetIO().DisplaySize;
  const float columns = static_cast<float>(m_width) / window.x;
  const float rows = static_cast<float>(m_height) / window.y;
  const int x0 = static_cast<int>(std::floor(box.x0 * columns));
  const int y0 = static_cast<int>(std::floor(box.y0 * rows));
  const int x1 = std::min(m_width, static_cast<int>(std::ceil(box.x1 * columns)));
  const int y1 = std::min(m_height, static_cast<int>(std::ceil(box.y1 * rows)));
  return {x0, y0, x1 - x0, y1 - y0};
}

void Screen::DrawInk(Folio::Ink ink, const Look& look) {
  if (m_showsInk && !ink.capsules.empty()) m_moving.push_back({{}, std::move(ink), look});
}

void Screen::DrawFill(Folio::FillGeometry fill) {
  if (!m_showsInk || (fill.mesh.indices.empty() && fill.lines.empty())) return;
  m_moving.push_back({std::move(fill), {}, {}});
}

ImVec2 Screen::Place(Folio::Point2D p) const {
  const double scale = m_view.Scale();
  return ImVec2(static_cast<float>((p.x - m_view.corner.x) * scale),
                static_cast<float>((p.y - m_view.corner.y) * scale));
}

void Screen::DrawRing(Folio::Point2D center, double radiusMm, Folio::ColorRgba color) {
  if (m_liveMarks) {
    constexpr int kSides = 24;
    const double halfLineMm = 0.75 / m_view.Scale();
    const auto corner = [&](int i) {
      const double angle = 2.0 * std::numbers::pi * i / kSides;
      return Folio::Point2D{center.x + radiusMm * std::cos(angle),
                            center.y + radiusMm * std::sin(angle)};
    };
    for (int i = 0; i < kSides; ++i) {
      AddLiveMark(Mark::Ring, corner(i), corner(i + 1), halfLineMm, color);
    }
    return;
  }
  m_marks->AddCircle(Place(center), static_cast<float>(radiusMm * m_view.Scale()),
                     color.ToGpuRgba(), 0, 1.5f);
}

void Screen::DrawDot(Folio::Point2D center, float radiusPx, Folio::ColorRgba color) {
  if (m_liveMarks) {
    AddLiveMark(Mark::Dot, center, center, radiusPx / m_view.Scale(), color);
    return;
  }
  m_marks->AddCircleFilled(Place(center), radiusPx, color.ToGpuRgba());
}

void Screen::DrawCross(Folio::Point2D center, float radiusPx, Folio::ColorRgba color) {
  if (m_liveMarks) {
    const double arm = radiusPx / m_view.Scale();
    const double halfLineMm = 0.5 / m_view.Scale();
    AddLiveMark(Mark::Cross, {center.x - arm, center.y}, {center.x + arm, center.y}, halfLineMm,
                color);
    AddLiveMark(Mark::Cross, {center.x, center.y - arm}, {center.x, center.y + arm}, halfLineMm,
                color);
    return;
  }
  const ImVec2 p = Place(center);
  m_marks->AddLine({p.x - radiusPx, p.y}, {p.x + radiusPx, p.y}, color.ToGpuRgba(), 1.0f);
  m_marks->AddLine({p.x, p.y - radiusPx}, {p.x, p.y + radiusPx}, color.ToGpuRgba(), 1.0f);
}

void Screen::DrawLine(Folio::Point2D from, Folio::Point2D to, Folio::ColorRgba color) {
  if (m_liveMarks) {
    AddLiveMark(Mark::Line, from, to, 0.75 / m_view.Scale(), color);
    return;
  }
  m_marks->AddLine(Place(from), Place(to), color.ToGpuRgba(), 1.5f);
}

void Screen::StartLiveMarks(Folio::Ink& ink) {
  m_liveMarks = &ink;
  m_lastMark = Mark::None;
}

void Screen::FinishLiveMarks() {
  if (m_lastMark != Mark::None) {
    m_liveMarks->coatEnds.push_back(static_cast<uint32_t>(m_liveMarks->capsules.size()));
  }
  m_liveMarks = nullptr;
}

// Each kind of mark is a coat of its own. The front layer looks per coat for what changed, so only
// the new marks at the pen are drawn, and not all of them again.
void Screen::AddLiveMark(Mark kind, Folio::Point2D from, Folio::Point2D to, double radiusMm,
                         Folio::ColorRgba color) {
  const uint32_t rgba = color.ToGpuRgba();
  const bool isNewKind = kind != m_lastMark || rgba != m_lastMarkColor;
  if (isNewKind && !m_liveMarks->capsules.empty()) {
    m_liveMarks->coatEnds.push_back(static_cast<uint32_t>(m_liveMarks->capsules.size()));
  }
  m_lastMark = kind;
  m_lastMarkColor = rgba;

  Folio::CapsuleInstance mark{};
  mark.pointA = {static_cast<float>(from.x), static_cast<float>(from.y)};
  mark.pointB = {static_cast<float>(to.x), static_cast<float>(to.y)};
  mark.radii = {static_cast<float>(radiusMm), static_cast<float>(radiusMm)};
  mark.colorRgba = mark.colorRgbaEnd = rgba;
  m_liveMarks->capsules.push_back(mark);
}

// -------------------------------------------------------------------------------------------------
// The page
// -------------------------------------------------------------------------------------------------

bool Screen::DrawMovingStrokes(const Page& page, const Playback& playback, double nowSec) {
  if (!m_showsInk) return false;
  bool any = false;
  for (const auto& item : page.GetStrokes()) {
    if (!playback.IsMoving(item->stroke, nowSec)) continue;
    any = true;
    if (IsVisible(item->bounds, m_view, ImGui::GetIO().DisplaySize)) {
      DrawFill(MakeFill(*item));
      DrawInk(playback.Draw(item->stroke, nowSec, m_drawSettings), Look(item->stroke.brush));
    }
  }
  return any;
}

void Screen::Render(const Page& page, const Playback& playback, double nowSec) {
  DrawFinishedStrokes(page, playback, nowSec);

  // The ink that moves goes on a copy. First take away what was drawn there in the last frame.
  if (!m_changed.IsEmpty()) {
    m_painter.CopyToPage(ToPicture(m_changed));
    m_changed = {};
  }
  if (m_moving.empty()) return;
  m_painter.StartDrawing(Painter::Picture::Page, GetTransform());
  for (MovingInk& moving : m_moving) {
    for (const Box& box :
         {FindBox(moving.fill.mesh), FindBox(moving.fill.lines), FindBox(moving.ink.capsules)}) {
      m_changed = Join(m_changed, box);
    }
    PaintFill(std::move(moving.fill));
    m_painter.DrawInk(std::move(moving.ink), moving.look);
  }
  m_painter.FinishDrawing();
  m_moving.clear();
}

void Screen::DrawFinishedStrokes(const Page& page, const Playback& playback, double nowSec) {
  std::vector<std::shared_ptr<const PageStroke>> wanted;
  if (m_showsInk) {
    for (const auto& item : page.GetStrokes()) {
      if (!playback.IsMoving(item->stroke, nowSec)) wanted.push_back(item);
    }
  }

  // Strokes that were only added on top are drawn over the picture. After any other change it
  // starts again from empty paper.
  const bool onlyAdded = !m_isEmpty && m_view == m_drawnView &&
                         wanted.size() >= m_inPicture.size() &&
                         std::equal(m_inPicture.begin(), m_inPicture.end(), wanted.begin());
  const size_t first = onlyAdded ? m_inPicture.size() : 0;
  if (onlyAdded && first == wanted.size()) return;
  m_changed = {0.0f, 0.0f, ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y};

  m_painter.StartDrawing(Painter::Picture::Finished, GetTransform());
  if (!onlyAdded) m_painter.Clear(m_paper);

  // Plain strokes of one color are collected and drawn together, which is much faster than one by
  // one
  constexpr size_t kMostTogether = 100000;  // Capsules
  Folio::Ink together;
  const auto drawTogether = [&] {
    if (together.capsules.empty()) return;
    m_painter.DrawInk(std::move(together), {});
    together = {};
  };
  // From 100 % on, every detail: then a stroke does not change when the pen lifts
  const Folio::DrawDetail detail{m_view.zoom < 1.0 ? m_view.Scale() : 0.0, m_detailErrorPx};
  for (size_t i = first; i < wanted.size(); ++i) {
    if (!IsVisible(wanted[i]->bounds, m_view, ImGui::GetIO().DisplaySize)) continue;
    const Folio::Stroke& stroke = wanted[i]->stroke;
    if (wanted[i]->fill.type != Folio::InfillType::None) {
      drawTogether();
      PaintFill(MakeFill(*wanted[i]));
    }
    if (stroke.points.empty()) continue;
    Folio::Ink ink = Folio::Draw(stroke, detail, m_drawSettings);
    const Look look(stroke.brush);
    if (IsPlain(ink, look) && !ink.capsules.empty()) {
      const bool isSameColor = together.capsules.empty() || together.capsules.front().colorRgba ==
                                                                ink.capsules.front().colorRgba;
      if (!isSameColor) drawTogether();
      together.capsules.insert(together.capsules.end(), ink.capsules.begin(), ink.capsules.end());
      if (together.capsules.size() > kMostTogether) drawTogether();
    } else {
      drawTogether();
      m_painter.DrawInk(std::move(ink), look);
    }
  }
  drawTogether();
  m_painter.FinishDrawing();

  m_inPicture = std::move(wanted);
  m_drawnView = m_view;
  m_isEmpty = false;
}

}  // namespace Inspector
