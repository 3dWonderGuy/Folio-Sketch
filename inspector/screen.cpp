#include "inspector/screen.hpp"

#include <backends/imgui_impl_opengl3.h>
#include <imgui.h>
#include "inspector/opengl.hpp"
#include "inspector/paper.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <utility>

namespace Inspector {
namespace {

// The color halfway along a capsule. Its colors come already multiplied by their opacity, which the
// UI library does not expect, so that is undone. If `solid`, it is not see-through.
ImU32 MiddleColor(const Folio::CapsuleInstance& c, bool solid) {
  const auto channel = [&](int shift) {
    return 0.5f *
           static_cast<float>(((c.colorRgba >> shift) & 0xFF) + ((c.colorRgbaEnd >> shift) & 0xFF));
  };
  const float opacity = std::max(1.0f, channel(24));
  const auto full = [&](int shift) {
    return static_cast<int>(std::min(255.0f, channel(shift) * 255.0f / opacity + 0.5f));
  };
  return IM_COL32(full(0), full(8), full(16), solid ? 255 : static_cast<int>(opacity + 0.5f));
}

bool IsSeeThrough(const Folio::CapsuleInstance& c) {
  return (c.colorRgba >> 24) < 255 || (c.colorRgbaEnd >> 24) < 255;
}

// For a see-through coat on an empty layer: where its pieces overlap, the least see-through one
// counts, instead of both together
void KeepMostSolid(const ImDrawList*, const ImDrawCmd*) {
  glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);
  glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ONE);
}

// Makes a layer more see-through, by as much as what is drawn on it is opaque
void MakeSeeThrough(const ImDrawList*, const ImDrawCmd*) {
  glBlendEquation(GL_FUNC_ADD);
  glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
}

// For a layer whose colors are already multiplied by their opacity
void UseMultipliedColors(const ImDrawList*, const ImDrawCmd*) {
  glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

// A short line with round ends that may differ in size
void DrawCapsule(ImDrawList& list, ImVec2 a, ImVec2 b, float radiusA, float radiusB, ImU32 color) {
  radiusA = std::max(radiusA, 0.5f);  // Thinner than a pixel would flicker
  radiusB = std::max(radiusB, 0.5f);
  const float dx = b.x - a.x, dy = b.y - a.y;
  const float length = std::hypot(dx, dy);

  // One end covers the other
  if (length <= std::abs(radiusA - radiusB) + 0.01f) {
    if (radiusA > radiusB)
      list.AddCircleFilled(a, radiusA, color);
    else
      list.AddCircleFilled(b, radiusB, color);
    return;
  }

  // Half a circle at each end, a little more or less where the sizes differ. The straight sides
  // follow by themselves.
  const float direction = std::atan2(dy, dx);
  const float side = std::acos((radiusA - radiusB) / length);
  list.PathArcTo(b, radiusB, direction - side, direction + side);
  list.PathArcTo(a, radiusA, direction + side, direction + 2.0f * std::numbers::pi_v<float> - side);
  list.PathFillConvex(color);
}

bool IsVisible(const Folio::BoundingBox2D& box, const View& view, ImVec2 size) {
  const Folio::Point2D end = view.ToPage(size.x, size.y);
  return box.x1 > view.corner.x && box.x0 < end.x && box.y1 > view.corner.y && box.y0 < end.y;
}

}  // namespace

// -------------------------------------------------------------------------------------------------
// Pictures
// -------------------------------------------------------------------------------------------------

Screen::~Screen() {
  DeletePictures();
  glDeleteTextures(1, &m_paperTexture);
}

void Screen::DeletePictures() {
  for (Picture* picture : {&m_finished, &m_page, &m_stroke, &m_coat}) {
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
  for (Picture* picture : {&m_finished, &m_page, &m_stroke, &m_coat}) {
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

void Screen::MakePaperTexture() {
  const std::vector<uint8_t> pixels = MakePaper();
  GLint textureBefore = 0;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &textureBefore);
  glGenTextures(1, &m_paperTexture);
  glBindTexture(GL_TEXTURE_2D, m_paperTexture);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kPaperPixels, kPaperPixels, 0, GL_RGBA, GL_UNSIGNED_BYTE,
               pixels.data());
  glGenerateMipmap(GL_TEXTURE_2D);  // So that it does not flicker when it is small
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
  glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(textureBefore));
}

void Screen::SetPaper(Folio::ColorRgba color) {
  m_paper = color;
  m_isEmpty = true;
}

void Screen::Begin(const View& view) {
  const ImGuiIO& io = ImGui::GetIO();
  const int width = std::max(1, static_cast<int>(io.DisplaySize.x * io.DisplayFramebufferScale.x));
  const int height = std::max(1, static_cast<int>(io.DisplaySize.y * io.DisplayFramebufferScale.y));
  if (width != m_width || height != m_height) MakePictures(width, height);

  if (m_paperTexture == 0) MakePaperTexture();

  m_view = view;
  m_moving.clear();
  m_marks = ImGui::GetBackgroundDrawList();
  AddLayer(*m_marks, m_page, {0.0f, 0.0f, io.DisplaySize.x, io.DisplaySize.y}, 1.0f);
}

// -------------------------------------------------------------------------------------------------
// Ink
// -------------------------------------------------------------------------------------------------

void Screen::AddCapsules(ImDrawList& list, std::span<const Folio::CapsuleInstance> capsules,
                         bool solid) const {
  const double scale = m_view.Scale();
  const auto place = [&](const Folio::CapsuleVec2& p) { return Place({p.x, p.y}); };
  const auto draw = [&](const Folio::CapsuleInstance& c) {
    if ((c.colorRgba >> 24) == 0 && (c.colorRgbaEnd >> 24) == 0) return;  // Faded away
    DrawCapsule(list, place(c.pointA), place(c.pointB), static_cast<float>(c.radii.x * scale),
                static_cast<float>(c.radii.y * scale), MiddleColor(c, solid));
  };

  // Steps shorter than a pixel are joined into one. Drawing them all is slow, and their soft edges
  // would add up to a rough one.
  if (capsules.empty()) return;
  Folio::CapsuleInstance joined = capsules.front();
  for (const Folio::CapsuleInstance& c : capsules.subspan(1)) {
    const bool continues = c.pointA.x == joined.pointB.x && c.pointA.y == joined.pointB.y &&
                           c.colorRgba == joined.colorRgba && c.colorRgbaEnd == joined.colorRgbaEnd;
    const double length =
        std::hypot(c.pointB.x - joined.pointA.x, c.pointB.y - joined.pointA.y) * scale;
    if (continues && length < 1.0) {
      joined.pointB = c.pointB;
      joined.radii.y = c.radii.y;
    } else {
      draw(joined);
      joined = c;
    }
  }
  draw(joined);
}

// Its colors are already multiplied by their opacity
void Screen::AddFill(ImDrawList& list, const Picture& target,
                     const Folio::FillGeometry& fill) const {
  if (!fill.mesh.indices.empty()) {
    list.AddCallback(UseMultipliedColors, nullptr);
    list.PrimReserve(static_cast<int>(fill.mesh.indices.size()),
                     static_cast<int>(fill.mesh.vertices.size()));
    const unsigned int first = list._VtxCurrentIdx;
    for (const Folio::FillVertex& v : fill.mesh.vertices) {
      list.PrimWriteVtx(Place({v.x, v.y}), ImGui::GetFontTexUvWhitePixel(), v.colorRgba);
    }
    for (const uint32_t i : fill.mesh.indices) list.PrimWriteIdx(first + i);
    list.AddCallback(ImDrawCallback_ResetRenderState, nullptr);
  }
  if (!fill.lines.empty()) {
    Look look;
    look.opacity = fill.lineOpacity;
    DrawInkTo(list, target, {fill.lines, {}}, look);
  }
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
  Box box{window.x, window.y, 0.0f, 0.0f};
  for (const Folio::CapsuleInstance& c : capsules) {
    const float radius = static_cast<float>(std::max(c.radii.x, c.radii.y) * m_view.Scale()) + 2.0f;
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

void Screen::ClearLayer(const Picture& layer, const Box& box) const {
  int x = 0, y = 0, width = 0, height = 0;
  ToPicture(box, x, y, width, height);
  glBindFramebuffer(GL_FRAMEBUFFER, layer.framebuffer);
  glEnable(GL_SCISSOR_TEST);
  glScissor(x, y, width, height);
  glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
  glClear(GL_COLOR_BUFFER_BIT);
  glDisable(GL_SCISSOR_TEST);
}

// Puts one picture on another at the same place
void Screen::AddLayer(ImDrawList& list, const Picture& layer, const Box& box, float opacity) const {
  const ImVec2 window = ImGui::GetIO().DisplaySize;
  const int share = static_cast<int>(opacity * 255.0f + 0.5f);
  // OpenGL counts rows from the bottom, so the picture is turned over
  list.AddImage(static_cast<ImTextureID>(layer.texture), {box.x0, box.y0}, {box.x1, box.y1},
                {box.x0 / window.x, 1.0f - box.y0 / window.y},
                {box.x1 / window.x, 1.0f - box.y1 / window.y},
                IM_COL32(share, share, share, share));
}

// Takes the ink away where the pencil skips. The pattern lies still on the page.
void Screen::RoughenLayer(ImDrawList& list, const Box& box, const Look& look) const {
  const double cells = look.grainScale / kPaperCells;
  const auto place = [&](float x, float y) {
    const Folio::Point2D p = m_view.ToPage(x, y);
    return ImVec2(static_cast<float>(p.x * cells), static_cast<float>(p.y * cells));
  };
  const int strength = static_cast<int>(std::clamp(look.grain, 0.0f, 1.0f) * 255.0f + 0.5f);
  list.AddCallback(MakeSeeThrough, nullptr);
  list.AddImage(static_cast<ImTextureID>(m_paperTexture), {box.x0, box.y0}, {box.x1, box.y1},
                place(box.x0, box.y0), place(box.x1, box.y1), IM_COL32(255, 255, 255, strength));
}

void Screen::StartList(ImDrawList& list) const {
  list._ResetForNewFrame();
  list.PushTexture(ImGui::GetIO().Fonts->TexRef);
  list.PushClipRectFullScreen();
}

void Screen::Send(ImDrawList& list, const Picture& target) const {
  const ImGuiIO& io = ImGui::GetIO();
  ImDrawData drawing;
  drawing.Valid = true;
  drawing.DisplaySize = io.DisplaySize;
  drawing.FramebufferScale = io.DisplayFramebufferScale;
  drawing.Textures = ImGui::GetDrawData()->Textures;  // Sends new letters to the graphics chip
  drawing.AddDrawList(&list);
  glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
  ImGui_ImplOpenGL3_RenderDrawData(&drawing);
  StartList(list);
}

// `list` collects what goes to `target`, and may be sent on the way
void Screen::DrawCoats(ImDrawList& list, const Picture& target, const Folio::Ink& ink,
                       const Look& look) const {
  const std::span<const Folio::CapsuleInstance> all = ink.capsules;
  size_t start = 0;
  const auto drawUntil = [&](size_t end) {
    const auto coat = all.subspan(start, end - start);
    start = end;
    if (look.grain <= 0.0f && std::none_of(coat.begin(), coat.end(), IsSeeThrough)) {
      AddCapsules(list, coat, true);
      return;
    }
    const Box box = FindBox(coat);
    if (box.IsEmpty()) return;
    ClearLayer(m_coat, box);
    ImDrawList layer(ImGui::GetDrawListSharedData());
    StartList(layer);
    layer.AddCallback(KeepMostSolid, nullptr);
    AddCapsules(layer, coat, false);
    if (look.grain > 0.0f) RoughenLayer(layer, box, look);
    layer.AddCallback(ImDrawCallback_ResetRenderState, nullptr);
    Send(layer, m_coat);
    AddLayer(list, m_coat, box, 1.0f);
    Send(list, target);  // Before the layer is used again
  };
  for (const uint32_t end : ink.coatEnds) drawUntil(end);
  if (start < all.size()) drawUntil(all.size());
}

void Screen::DrawInkTo(ImDrawList& list, const Picture& target, const Folio::Ink& ink,
                       const Look& look) const {
  if (look.opacity >= 1.0f) {
    DrawCoats(list, target, ink, look);
    return;
  }
  const Box box = FindBox(ink.capsules);
  if (box.IsEmpty()) return;
  ClearLayer(m_stroke, box);
  ImDrawList layer(ImGui::GetDrawListSharedData());
  StartList(layer);
  DrawCoats(layer, m_stroke, ink, look);
  Send(layer, m_stroke);
  list.AddCallback(UseMultipliedColors, nullptr);
  AddLayer(list, m_stroke, box, look.opacity);
  list.AddCallback(ImDrawCallback_ResetRenderState, nullptr);
  Send(list, target);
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
  m_marks->AddCircle(Place(center), static_cast<float>(radiusMm * m_view.Scale()),
                     color.ToGpuRgba(), 0, 1.5f);
}

void Screen::DrawDot(Folio::Point2D center, float radiusPx, Folio::ColorRgba color) {
  m_marks->AddCircleFilled(Place(center), radiusPx, color.ToGpuRgba());
}

void Screen::DrawCross(Folio::Point2D center, float radiusPx, Folio::ColorRgba color) {
  const ImVec2 p = Place(center);
  m_marks->AddLine({p.x - radiusPx, p.y}, {p.x + radiusPx, p.y}, color.ToGpuRgba(), 1.0f);
  m_marks->AddLine({p.x, p.y - radiusPx}, {p.x, p.y + radiusPx}, color.ToGpuRgba(), 1.0f);
}

void Screen::DrawLine(Folio::Point2D from, Folio::Point2D to, Folio::ColorRgba color) {
  m_marks->AddLine(Place(from), Place(to), color.ToGpuRgba(), 1.5f);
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
      DrawInk(playback.Draw(item->stroke, nowSec), Look(item->stroke.brush));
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
  if (!m_moving.empty()) {
    ImDrawList list(ImGui::GetDrawListSharedData());
    StartList(list);
    for (const MovingInk& moving : m_moving) {
      AddFill(list, m_page, moving.fill);
      DrawInkTo(list, m_page, moving.ink, moving.look);
      for (const Box& box :
           {FindBox(moving.fill.mesh), FindBox(moving.fill.lines), FindBox(moving.ink.capsules)}) {
        m_changed = Join(m_changed, box);
      }
    }
    Send(list, m_page);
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

  // In portions, so that a very full page does not need much memory
  constexpr int kPortion = 200000;  // Corners
  ImDrawList list(ImGui::GetDrawListSharedData());
  StartList(list);
  for (size_t i = first; i < wanted.size(); ++i) {
    if (!IsVisible(wanted[i]->bounds, m_view, ImGui::GetIO().DisplaySize)) continue;
    const Folio::Stroke& stroke = wanted[i]->stroke;
    AddFill(list, m_finished, MakeFill(*wanted[i]));
    if (!stroke.points.empty()) {
      DrawInkTo(list, m_finished, Folio::Draw(stroke), Look(stroke.brush));
    }
    if (list.VtxBuffer.Size > kPortion) Send(list, m_finished);
  }
  Send(list, m_finished);

  m_inPicture = std::move(wanted);
  m_drawnView = m_view;
  m_isEmpty = false;
}

}  // namespace Inspector
