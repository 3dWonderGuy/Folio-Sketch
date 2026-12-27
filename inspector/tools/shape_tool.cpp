#include "inspector/tools/shape_tool.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <utility>
#include <vector>

#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

// Smaller is taken for a tap by mistake, mm
constexpr double kLeastSize = 1.0;

// A wave along the straight way from one place to another. The library needs only its points.
std::vector<Folio::Point2D> MakeWave(Folio::Point2D from, Folio::Point2D to, double heightMm,
                                     double lengthMm, bool isSine) {
  const double whole = std::hypot(to.x - from.x, to.y - from.y);
  if (whole <= 0.0) return {};
  const Folio::Point2D along{(to.x - from.x) / whole, (to.y - from.y) / whole};

  // A triangle wave is straight between its tips, which are at a quarter and three quarters
  const double step = lengthMm / (isSine ? 64.0 : 4.0);
  std::vector<Folio::Point2D> points;
  const auto add = [&](double at) {
    const double turn = at / lengthMm;  // 1 is one whole wave
    const double sine = std::sin(turn * 2.0 * std::numbers::pi);
    const double height = isSine ? sine : std::asin(sine) * 2.0 / std::numbers::pi;
    const double side = height * heightMm * 0.5;
    points.push_back(
        {from.x + along.x * at + along.y * side, from.y + along.y * at - along.x * side});
  };
  for (int i = 0; i * step < whole; ++i) add(i * step);
  add(whole);
  return points;
}

}  // namespace

const ShapeTool::Choice ShapeTool::kChoices[] = {
    {"Line", Folio::ShapeKind::Line, Wave::None},
    {"Rectangle", Folio::ShapeKind::Rectangle, Wave::None},
    {"Rounded rectangle", Folio::ShapeKind::RoundedRectangle, Wave::None},
    {"Ellipse", Folio::ShapeKind::Ellipse, Wave::None},
    {"Triangle", Folio::ShapeKind::Triangle, Wave::None},
    {"Right triangle", Folio::ShapeKind::RightTriangle, Wave::None},
    {"Parallelogram", Folio::ShapeKind::Parallelogram, Wave::None},
    {"Regular polygon", Folio::ShapeKind::RegularPolygon, Wave::None},
    {"Star", Folio::ShapeKind::Star, Wave::None},
    {"Heart", Folio::ShapeKind::Heart, Wave::None},
    {"Sine wave", Folio::ShapeKind::None, Wave::Sine},
    {"Triangle wave", Folio::ShapeKind::None, Wave::Triangle},
};

ShapeTool::ShapeTool(Page& page, const Folio::Brush& brush, const Folio::InfillStyle& fill)
    : m_page(page), m_brush(brush), m_fill(fill) {}

// -------------------------------------------------------------------------------------------------
// Drawing
// -------------------------------------------------------------------------------------------------

void ShapeTool::Down(const Folio::StylusInputPoint& sample, double) {
  m_isDown = true;
  m_drawing = {};
  m_drawing.choice = m_choice;
  m_drawing.from = sample;
  Drag(sample);
}

void ShapeTool::Move(const Folio::StylusInputPoint& sample) { Drag(sample); }

void ShapeTool::Drag(Folio::Point2D to) {
  const Choice& choice = kChoices[m_drawing.choice];
  const Folio::Point2D from = m_drawing.from;
  m_drawing.to = to;
  if (choice.wave != Wave::None) return;
  if (choice.kind == Folio::ShapeKind::Line) {
    m_drawing.shape = Folio::ShapeFromLine(from, to);
    return;
  }

  double width = to.x - from.x, height = to.y - from.y;  // Below 0 to the left and upwards
  if (m_isEven) {
    const double size = std::max(std::abs(width), std::abs(height));
    width = std::copysign(size, width);
    height = std::copysign(size, height);
  }
  Folio::ShapeDefinition& shape = m_drawing.shape;
  shape = m_details;
  shape.kind = choice.kind;
  shape.center = m_fromMiddle ? from : Folio::Point2D{from.x + width / 2.0, from.y + height / 2.0};
  shape.width = std::abs(width) * (m_fromMiddle ? 2.0 : 1.0);
  shape.height = std::abs(height) * (m_fromMiddle ? 2.0 : 1.0);
}

void ShapeTool::Up() {
  m_isDown = false;
  const Folio::Point2D from = m_drawing.from, to = m_drawing.to;
  if (std::hypot(to.x - from.x, to.y - from.y) < kLeastSize) return;
  m_page.Begin();
  m_page.Add(MakeStroke(m_drawing), 0, GetFill());
  m_page.Commit();
  m_last = m_drawing;
  m_onPage = m_page.GetStrokes().back();
}

void ShapeTool::Cancel() { m_isDown = false; }

void ShapeTool::Draw(Screen& screen, Folio::Point2D, double) {
  if (!m_isDown) return;
  const Folio::Stroke stroke = MakeStroke(m_drawing);
  screen.DrawFill(Folio::Fill(stroke.shape, GetFill(), screen.GetSoftEdgeMm()));
  if (!stroke.points.empty()) screen.DrawInk(Folio::Draw(stroke), Look(stroke.brush));
}

Folio::Stroke ShapeTool::MakeStroke(const Drawing& drawing) const {
  const Wave wave = kChoices[drawing.choice].wave;
  if (wave != Wave::None) {
    return Folio::MakeStroke(
        MakeWave(drawing.from, drawing.to, m_waveHeightMm, m_waveLengthMm, wave == Wave::Sine),
        m_brush);
  }
  Folio::Stroke stroke = Folio::MakeStroke(drawing.shape, m_brush);
  const bool hasFill = drawing.shape.IsClosed() && m_fill.type != Folio::InfillType::None;
  if (!m_hasOutline && hasFill) stroke.points.clear();  // Without either it would be invisible
  return stroke;
}

Folio::InfillStyle ShapeTool::GetFill() const {
  Folio::InfillStyle fill = m_fill;
  fill.outlineWidthMm = m_brush.widthMm;
  return fill;
}

void ShapeTool::Redraw() {
  const auto onPage = m_onPage.lock();
  if (!onPage) return;
  if (auto redrawn = m_page.Swap(onPage, MakeStroke(m_last), 0, GetFill())) m_onPage = redrawn;
}

// -------------------------------------------------------------------------------------------------
// Settings
// -------------------------------------------------------------------------------------------------

bool ShapeTool::ShowSettings() {
  Label("Shape");
  if (ImGui::BeginCombo("##shape", kChoices[m_choice].name, ImGuiComboFlags_HeightLargest)) {
    for (size_t i = 0; i < std::size(kChoices); ++i) {
      if (ImGui::Selectable(kChoices[i].name, i == m_choice)) m_choice = i;
    }
    ImGui::EndCombo();
  }
  const Choice& choice = kChoices[m_choice];
  if (choice.wave != Wave::None) {
    ImGui::TextDisabled("Drag from its start to its end.");
    bool changed = Slider("Height", m_waveHeightMm, 1.0f, 100.0f, "%.0f mm", "From top to bottom.");
    changed |= Slider("Length of one wave", m_waveLengthMm, 2.0f, 100.0f, "%.0f mm");
    return changed;
  }
  if (choice.kind == Folio::ShapeKind::Line) {
    ImGui::TextDisabled("Drag from its start to its end.");
    return false;
  }

  Toggle("Start in the middle", m_fromMiddle, "Off: the drag goes from corner to corner.");
  Toggle("As wide as high", m_isEven, "Makes squares and circles.");
  bool changed =
      Toggle("Outline", m_hasOutline, "Off shows only the fill, and how its edge looks.");
  if (choice.kind == Folio::ShapeKind::RegularPolygon || choice.kind == Folio::ShapeKind::Star) {
    const bool isStar = choice.kind == Folio::ShapeKind::Star;
    changed |= Slider(isStar ? "Tips" : "Sides", m_details.sides, 3, 12);
  }
  float value = static_cast<float>(m_details.innerRatio);
  if (choice.kind == Folio::ShapeKind::Star &&
      Slider("Inner size", value, 0.1f, 0.9f, "%.2f", "Of the dips, as a share of the tips.")) {
    m_details.innerRatio = value;
    changed = true;
  }
  value = static_cast<float>(m_details.cornerRadiusMm);
  if (choice.kind == Folio::ShapeKind::RoundedRectangle &&
      Slider("Corner radius", value, 0.0f, 30.0f, "%.0f mm")) {
    m_details.cornerRadiusMm = value;
    changed = true;
  }
  value = static_cast<float>(m_details.rotationRad);
  if (DegreeSlider("Turned by", value, -180.0f, 180.0f, "%.0f deg")) {
    m_details.rotationRad = value;
    changed = true;
  }

  // These are about the last shape, if that is of the kind that is chosen
  if (m_last.shape.kind != choice.kind || m_onPage.expired()) return changed;
  Folio::ShapeDefinition& last = m_last.shape;
  if (changed) {
    last.sides = m_details.sides;
    last.innerRatio = m_details.innerRatio;
    last.cornerRadiusMm = m_details.cornerRadiusMm;
    last.rotationRad = m_details.rotationRad;
  }
  for (auto& [label, size] : {std::pair{"Width of the last one", &last.width},
                              std::pair{"Height of the last one", &last.height}}) {
    value = static_cast<float>(*size);
    if (!Slider(label, value, 1.0f, 200.0f, "%.0f mm")) continue;
    *size = value;
    changed = true;
  }
  return changed;
}

}  // namespace Inspector
