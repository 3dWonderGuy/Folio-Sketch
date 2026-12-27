#include "inspector/tools/pen_tool.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <span>
#include <utility>

#include "inspector/stopwatch.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

constexpr Folio::ColorRgba kBlue{0, 115, 255, 255};

bool IsGray(const Folio::ColorRgba& c) {
  constexpr int kHardlyAny = 24;
  return std::max({c.r, c.g, c.b}) - std::min({c.r, c.g, c.b}) < kHardlyAny;
}

// Whether parts of the brush have the pen's color, turned round the color wheel
bool TurnsColor(const Folio::Brush& brush) {
  return std::any_of(brush.coats.begin(), brush.coats.end(), [](const auto& coat) {
    return coat.colorMode != Folio::CoatColorMode::FixedColor &&
           (coat.hueOffsetDeg != 0.0f ||
            std::any_of(coat.modulators.begin(), coat.modulators.end(), [](const auto& rule) {
              return rule.target == Folio::ModulatorTarget::HueShiftDeg;
            }));
  });
}

// Turns a shape level, upright or diagonal if it nearly is. This is an example of what an app does
// itself: only the app knows what else is on the page to line up with.
void Straighten(Folio::ShapeDefinition& shape, double withinDeg) {
  constexpr double kPi = std::numbers::pi;
  double step = kPi / 4.0;
  if (shape.kind == Folio::ShapeKind::Heart) step = 2.0 * kPi;  // Only upright
  if (shape.kind == Folio::ShapeKind::RegularPolygon || shape.kind == Folio::ShapeKind::Star) {
    step = kPi / shape.sides;  // On any of its sides
  }
  const double nearest = std::round(shape.rotationRad / step) * step;
  if (std::abs(shape.rotationRad - nearest) > withinDeg * kPi / 180.0) return;

  if (shape.kind == Folio::ShapeKind::Line) {
    // Turn it about its start, which must stay where it is
    const double half = 0.5 * shape.width;
    shape.center.x += half * (std::cos(nearest) - std::cos(shape.rotationRad));
    shape.center.y += half * (std::sin(nearest) - std::sin(shape.rotationRad));
  }
  shape.rotationRad = nearest;
}

}  // namespace

PenTool::PenTool(Page& page) : m_page(page) {
  m_pen.SetShapeAdjuster([this](const Folio::ShapeDrag&, Folio::ShapeDefinition& shape) {
    Straighten(shape, m_straightenDeg);
  });

  Folio::Brush plain;
  plain.name = "Plain pen";
  plain.widthMm = 0.8f;
  plain.color = {235, 236, 240, 255};  // Seen on a dark page
  m_brushes.push_back(plain);
  for (Folio::Brush& brush : Folio::GetAllBrushes()) m_brushes.push_back(std::move(brush));
  m_brush = m_brushes.front();
}

void PenTool::Down(const Folio::StylusInputPoint& sample, double zoom) {
  m_lastSample = sample;
  Send({Action::Kind::Down, sample, static_cast<float>(zoom)});
}

void PenTool::Move(const Folio::StylusInputPoint& sample) {
  m_lastSample = sample;
  Send({Action::Kind::Move, sample});
}

void PenTool::Up() { Send({Action::Kind::Up, m_lastSample}); }

void PenTool::Lift() { Send({Action::Kind::Lift, m_lastSample}); }

void PenTool::Return() { Send({Action::Kind::Return, m_lastSample}); }

void PenTool::Send(const Action& action) {
  if (m_latencyMs <= 0.0f && m_waiting.empty())
    Do(action);
  else
    m_waiting.push_back(action);
}

bool PenTool::Continue(double nowSec) {
  const double latencySec = m_latencyMs * 0.001;
  while (!m_waiting.empty() && m_waiting.front().sample.timestampSec + latencySec <= nowSec) {
    Do(m_waiting.front());
    m_waiting.pop_front();
  }
  FollowUndo();
  return !m_waiting.empty();
}

void PenTool::FollowUndo() {
  if (m_recording.isWriting || m_page.GetStrokes().empty()) return;
  const auto& newest = m_page.GetStrokes().back();
  if (m_recording.onPage.lock() == newest) return;
  const auto found = std::find_if(m_others.begin(), m_others.end(),
                                  [&](const Recording& r) { return r.onPage.lock() == newest; });
  if (found != m_others.end()) std::swap(*found, m_recording);
}

void PenTool::Do(const Action& action) {
  switch (action.kind) {
    case Action::Kind::Down:
      StartStroke(action.sample, action.zoom);
      break;
    case Action::Kind::Move:
      ContinueStroke(action.sample);
      break;
    case Action::Kind::Lift:
      LiftPen();
      break;
    case Action::Kind::Return:
      if (m_isLifted) ReturnPen();
      break;
    case Action::Kind::Up:
      if (!m_isLifted) FinishStroke();
      m_isLifted = false;
      m_page.Commit();
      break;
  }
}

void PenTool::OpenPage() {
  m_page.Begin();
  if (m_keepsOneStroke) m_page.RemoveAll();
}

void PenTool::StartStroke(const Folio::StylusInputPoint& sample, float zoom) {
  OpenPage();

  constexpr size_t kMostOthers = 100;
  std::erase_if(m_others, [](const Recording& r) { return r.onPage.expired(); });
  if (!m_recording.onPage.expired()) m_others.push_back(std::move(m_recording));
  if (m_others.size() > kMostOthers) m_others.pop_front();

  m_isShownLive = false;
  m_recording = {};
  m_recording.isWriting = true;
  m_recording.brush = m_brush;
  m_recording.zoom = zoom;
  m_recording.samples.push_back(sample);

  const Stopwatch watch;
  m_pen.Down(sample, m_brush, zoom);
  m_recording.allSamplesMs += watch.GetMs();
}

void PenTool::ContinueStroke(const Folio::StylusInputPoint& sample) {
  m_recording.samples.push_back(sample);
  const Stopwatch watch;
  m_pen.Move(sample);
  m_recording.allSamplesMs += watch.GetMs();
}

Folio::Stroke PenTool::Finish(Folio::Pen& pen) {
  m_recording.smoothed = pen.GetEngine().GetLiveModeledPoints();
  const Stopwatch watch;
  Folio::Stroke stroke = pen.Up();
  m_recording.penUpMs = watch.GetMs();

  // The library adds the last points as the pen lifts, so only now is the line complete. A snapped
  // one is a shape, and has no clean-up.
  if (stroke.shape.kind == Folio::ShapeKind::None) m_recording.smoothed = stroke.rawPoints;
  if (!m_settings.postProcessing.keepRawPoints) {
    stroke.rawPoints = std::vector<Folio::StrokePoint>();  // Not {}: that keeps the memory
  }

  m_recording.isWriting = false;
  m_recording.guess.clear();
  m_recording.kept = stroke.points;
  m_recording.shape = stroke.shape;
  return stroke;
}

void PenTool::FinishStroke() {
  Folio::Stroke stroke = Finish(m_pen);
  if (stroke.points.empty()) {
    m_page.Cancel();
    return;
  }
  m_page.Add(std::move(stroke), m_recording.smoothed.size());
  m_recording.onPage = m_page.GetStrokes().back();
}

// The stroke is finished right away. If it waited for the pen to come back, the guess at its end
// would become too old and go away, and then the end would come back: a flicker after every flick.
void PenTool::LiftPen() {
  if (m_pen.GetEngine().IsStrokeSnapped()) return;  // A shape has no guess, and can wait
  FinishStroke();
  m_isLifted = true;
}

// Rare, so it may cost more: the stroke is taken off the page and made again from its samples.
void PenTool::ReturnPen() {
  m_isLifted = false;
  m_page.Cancel();
  OpenPage();
  m_recording.onPage.reset();
  m_recording.isWriting = true;
  m_isShownLive = false;
  m_pen.Down(m_recording.samples.front(), m_recording.brush, m_recording.zoom);
  m_pen.Move(std::span(m_recording.samples).subspan(1));
}

std::shared_ptr<const PageStroke> PenTool::GetFinished() const {
  return m_recording.isWriting ? nullptr : m_recording.onPage.lock();
}

void PenTool::Cancel() {
  m_waiting.clear();
  m_isLifted = false;
  m_pen.Cancel();
  m_page.Cancel();
  m_recording = {};
}

const Folio::Ink* PenTool::MakeLiveInk(double nowSec) {
  if (!m_pen.IsDown()) return nullptr;
  m_isShownLive = true;
  const Folio::Ink& ink = MakeInk(nowSec);
  RecordProgress();
  return &ink;
}

const Folio::Ink& PenTool::MakeInk(double nowSec) {
  const Stopwatch watch;
  // With simulated latency the pen lives that much in the past
  const Folio::Ink& ink = m_pen.Frame(nowSec - m_latencyMs * 0.001);
  m_recording.slowestFrameMs = std::max(m_recording.slowestFrameMs, watch.GetMs());
  return ink;
}

void PenTool::Draw(Screen& screen, Folio::Point2D, double nowSec) {
  if (!m_pen.IsDown()) return;
  if (m_isShownLive) return;
  screen.DrawInk(MakeInk(nowSec), Look(m_brush));
  RecordProgress();
}

void PenTool::RecordProgress() {
  Folio::InkEngine& engine = m_pen.GetEngine();
  m_recording.smoothed = engine.GetLiveModeledPoints();
  m_recording.guess = engine.GetPredictedPoints();
  m_recording.holdProgress = m_pen.GetHoldProgress();
  if (engine.IsStrokeSnapped()) m_recording.shape = engine.GetSnappedShape();
}

void PenTool::RedrawLastStroke() {
  // A snapped stroke is a shape now, and no longer follows the pen
  if (m_recording.isWriting || m_recording.shape.kind != Folio::ShapeKind::None) return;
  // An erased one is only kept for undo
  const auto onPage = m_recording.onPage.lock();
  const auto& strokes = m_page.GetStrokes();  // Nearly always the last one
  if (std::find(strokes.rbegin(), strokes.rend(), onPage) == strokes.rend()) return;

  m_recording.brush = m_brush;
  Folio::Pen pen;
  pen.SetSettings(m_pen.GetSettings());
  const Stopwatch watch;
  pen.Down(m_recording.samples.front(), m_recording.brush, m_recording.zoom);
  pen.Move(std::span(m_recording.samples).subspan(1));
  m_recording.allSamplesMs = watch.GetMs();

  Folio::Stroke stroke = Finish(pen);
  stroke.endTimeSec = onPage->stroke.endTimeSec;
  const size_t pointsBefore = m_recording.smoothed.size();
  if (auto redrawn = m_page.Swap(onPage, std::move(stroke), pointsBefore))
    m_recording.onPage = redrawn;
}

void PenTool::SetSettings(const Folio::InkingConfig& settings) {
  m_settings = settings;
  ApplySettings();
}

void PenTool::SetLastStep(Step step) {
  if (step == m_lastStep || m_recording.isWriting) return;
  m_lastStep = step;
  ApplySettings();
}

void PenTool::ApplySettings() {
  Folio::InkingConfig used = m_settings;
  if (m_lastStep < Step::CleanUp) {
    used.dynamics.enableGaussianRadiusSmoothing = false;
    used.dynamics.tailTaperLengthMm = 0.0f;
    used.postProcessing.enableSimplification = false;
  }
  if (m_lastStep < Step::All) used.shapeSnapping.enableHoldToSnap = false;
  used.postProcessing.keepRawPoints = true;  // For the recording. Finish drops them again.
  m_pen.SetSettings(used);
  if (m_redrawLast) RedrawLastStroke();
}

bool PenTool::ShowTuning() {
  Toggle("Try changes on last stroke", m_redrawLast,
         "Changing a setting makes it again from the same pen movement.");
  const bool reset = ImGui::Button("Reset this tab", ImVec2(-1.0f, 0.0f));
  if (m_lastStep < Step::CleanUp) ImGui::TextDisabled("Off here: clean-up at pen up");
  if (m_lastStep < Step::All) ImGui::TextDisabled("Off here: snapping to shapes");
  ImGui::Separator();
  return reset;
}

void PenTool::ShowBrush() {
  bool changed = false;
  Toggle("Try changes on last stroke", m_redrawLast,
         "Changing the brush draws it again with the new one.");
  ImGui::Separator();

  Label("Brush");
  if (ImGui::BeginCombo("##brush", m_brushes[m_chosen].name.c_str(),
                        ImGuiComboFlags_HeightLargest)) {
    for (size_t i = 0; i < m_brushes.size(); ++i) {
      if (!ImGui::Selectable(m_brushes[i].name.c_str(), i == m_chosen)) continue;
      m_chosen = i;
      const Folio::ColorRgba color = m_brush.color;
      m_brush = m_brushes[i];
      // Many brushes make their colors by turning that of the pen round the color wheel. White and
      // gray are not on the wheel, so everything would stay gray.
      m_brush.color = TurnsColor(m_brush) && IsGray(color) ? kBlue : color;
      changed = true;
    }
    ImGui::EndCombo();
  }
  Label("Color");
  changed |= ColorPicker("color", m_brush.color);
  if (IsGray(m_brush.color) && TurnsColor(m_brush)) {
    ImGui::TextDisabled("This brush makes its colors from\nthe pen's. Gray and white have none.");
  }
  changed |= Slider("Width", m_brush.widthMm, 0.1f, 20.0f, "%.1f mm",
                    "Before pressure and speed change it.", ImGuiSliderFlags_Logarithmic);
  changed |= Slider("Opacity", m_brush.opacity, 0.05f, 1.0f, "%.2f");
  if (changed && m_redrawLast) RedrawLastStroke();
}

}  // namespace Inspector
