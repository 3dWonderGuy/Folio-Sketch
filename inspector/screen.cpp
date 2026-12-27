#include "inspector/screen.hpp"

#include <imgui.h>
#include "inspector/opengl.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <utility>

namespace Inspector {
namespace {

// The pictures here have their first row at the bottom, as is usual in OpenGL. On Android the
// renderers put it at the top, as the screen does, so there it is turned over.
#ifdef __ANDROID__
constexpr float kPictureTurn[16] = {1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
#else
constexpr const float* kPictureTurn = nullptr;
#endif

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

// If one of them cannot start, its log says why, and it draws nothing
Screen::Screen() {
  m_inkRenderer.Init();
  m_fillRenderer.Init();
}

Screen::~Screen() { DeletePictures(); }

void Screen::DeletePictures() {
  for (Picture* picture : {&m_finished, &m_page}) {
    glDeleteFramebuffers(1, &picture->framebuffer);
    glDeleteTextures(1, &picture->texture);
    *picture = {};
  }
}

void Screen::MakePictures(int width, int height) {
  DeletePictures();
  m_width = width;
  m_height = height;
  m_inPicture.clear();
  m_isEmpty = true;
  m_changed = {};

  GLint textureBefore = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &textureBefore);
  for (Picture* picture : {&m_finished, &m_page}) {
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

void Screen::SetEdgeStyle(const Folio::Backends::EdgeStyle& edge) {
  m_inkRenderer.SetEdgeStyle(edge);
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
  // OpenGL counts rows from the bottom, so the picture is turned over
  m_marks->AddImage(static_cast<ImTextureID>(m_page.texture), {0.0f, 0.0f}, io.DisplaySize,
                    {0.0f, 1.0f}, {1.0f, 0.0f});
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

void Screen::DrawTo(const Picture& target) const {
  glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
  glViewport(0, 0, m_width, m_height);
}

void Screen::DrawFillTo(const Picture& target, const Folio::FillGeometry& fill) {
  if (!fill.mesh.indices.empty()) {
    DrawTo(target);
    m_fillRenderer.Render(fill.mesh, GetTransform(), m_width, m_height, kPictureTurn);
  }
  if (!fill.lines.empty()) {
    Look look;
    look.opacity = fill.lineOpacity;
    DrawInkTo(target, {fill.lines, {}}, look);
  }
}

void Screen::DrawInkTo(const Picture& target, const Folio::Ink& ink, const Look& look) {
  DrawTo(target);
  m_inkRenderer.Render(ink.capsules, ink.coatEnds, GetTransform(), m_width, m_height,
                       look.ForRenderer(), look.coats, kPictureTurn);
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

void Screen::ToPicture(const Box& box, int& x, int& y, int& width, int& height) const {
  const ImVec2 window = ImGui::GetIO().DisplaySize;
  const float columns = static_cast<float>(m_width) / window.x;
  const float rows = static_cast<float>(m_height) / window.y;
  // OpenGL counts rows from the bottom
  x = static_cast<int>(box.x0 * columns);
  y = static_cast<int>((window.y - box.y1) * rows);
  width = std::min(m_width - x, static_cast<int>(std::ceil((box.x1 - box.x0) * columns)) + 1);
  height = std::min(m_height - y, static_cast<int>(std::ceil((box.y1 - box.y0) * rows)) + 1);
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
    int x = 0, y = 0, width = 0, height = 0;
    ToPicture(m_changed, x, y, width, height);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_finished.framebuffer);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_page.framebuffer);
    glBlitFramebuffer(x, y, x + width, y + height, x, y, x + width, y + height, GL_COLOR_BUFFER_BIT,
                      GL_NEAREST);
    m_changed = {};
  }
  for (const MovingInk& moving : m_moving) {
    DrawFillTo(m_page, moving.fill);
    DrawInkTo(m_page, moving.ink, moving.look);
    for (const Box& box :
         {FindBox(moving.fill.mesh), FindBox(moving.fill.lines), FindBox(moving.ink.capsules)}) {
      m_changed = Join(m_changed, box);
    }
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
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

  if (!onlyAdded) {
    glBindFramebuffer(GL_FRAMEBUFFER, m_finished.framebuffer);
    glClearColor(m_paper.r / 255.0f, m_paper.g / 255.0f, m_paper.b / 255.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
  }

  // Plain strokes of one color are collected and drawn together, which is much faster than one by
  // one
  constexpr size_t kMostTogether = 100000;  // Capsules
  Folio::Ink together;
  const auto drawTogether = [&] {
    if (together.capsules.empty()) return;
    DrawInkTo(m_finished, together, {});
    together.capsules.clear();
  };
  for (size_t i = first; i < wanted.size(); ++i) {
    if (!IsVisible(wanted[i]->bounds, m_view, ImGui::GetIO().DisplaySize)) continue;
    const Folio::Stroke& stroke = wanted[i]->stroke;
    if (wanted[i]->fill.type != Folio::InfillType::None) {
      drawTogether();
      DrawFillTo(m_finished, MakeFill(*wanted[i]));
    }
    if (stroke.points.empty()) continue;
    const Folio::Ink ink = Folio::Draw(stroke, m_drawSettings);
    const Look look(stroke.brush);
    if (IsPlain(ink, look) && !ink.capsules.empty()) {
      const bool isSameColor = together.capsules.empty() || together.capsules.front().colorRgba ==
                                                                ink.capsules.front().colorRgba;
      if (!isSameColor) drawTogether();
      together.capsules.insert(together.capsules.end(), ink.capsules.begin(), ink.capsules.end());
      if (together.capsules.size() > kMostTogether) drawTogether();
    } else {
      drawTogether();
      DrawInkTo(m_finished, ink, look);
    }
  }
  drawTogether();

  m_inPicture = std::move(wanted);
  m_drawnView = m_view;
  m_isEmpty = false;
}

}  // namespace Inspector
