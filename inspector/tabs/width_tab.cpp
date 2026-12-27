// How pressure, speed and tilt change the width of the line.

#include <imgui.h>

#include <algorithm>

#include "engine/stylus_dynamics.hpp"
#include "inspector/tabs/tab.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

// The line width at this raw pressure, before speed and tilt. The same as in the library, see
// InkEngine::WidthForPressure.
float GetWidthMm(float rawPressure, const Folio::InkingConfig& s, const Folio::Brush& brush) {
  const auto& d = s.dynamics;
  if (!d.usePressure || !brush.usePressure) return brush.widthMm;
  const auto [thin, thick] = std::minmax(d.minWidthMultiplier, d.maxWidthMultiplier);
  const float share = Folio::StylusDynamics::CalibratePressure(rawPressure, s);
  return brush.widthMm * (thin + share * (thick - thin));
}

// Across is the pressure from the pen, up is what the library makes of it. The dots are the
// pressures of the last stroke, the large one that of this moment.
void ShowPressureCurve(const Folio::InkingConfig& s, const Inspected& inspected) {
  // Flat enough to see it together with its sliders
  const float width = ImGui::GetContentRegionAvail().x;
  const ImVec2 size(width, width * 0.55f);
  const ImVec2 corner = ImGui::GetCursorScreenPos();
  const ImVec2 end(corner.x + size.x, corner.y + size.y);
  ImGui::InvisibleButton("curve", size);

  constexpr float kMargin = 6.0f;  // So that dots on the edge are whole
  const ImVec2 inside(size.x - 2.0f * kMargin, size.y - 2.0f * kMargin);
  const auto place = [&](float raw, float result) {
    return ImVec2(corner.x + kMargin + raw * inside.x, end.y - kMargin - result * inside.y);
  };
  const auto onCurve = [&](float raw) {
    return place(raw, Folio::StylusDynamics::CalibratePressure(raw, s));
  };

  ImDrawList* list = ImGui::GetWindowDrawList();
  list->AddRectFilled(corner, end, ImGui::GetColorU32(ImGuiCol_FrameBg), 6.0f);
  for (float part = 0.25f; part < 1.0f; part += 0.25f) {
    const ImU32 faint = ImGui::GetColorU32(ImGuiCol_TextDisabled, 0.25f);
    list->AddLine(place(part, 0.0f), place(part, 1.0f), faint);
    list->AddLine(place(0.0f, part), place(1.0f, part), faint);
  }
  // Where the curve would be if it changed nothing
  list->AddLine(place(0.0f, 0.0f), place(1.0f, 1.0f), ImGui::GetColorU32(ImGuiCol_TextDisabled));

  constexpr int kSteps = 128;
  ImVec2 curve[kSteps + 1];
  for (int i = 0; i <= kSteps; ++i) curve[i] = onCurve(static_cast<float>(i) / kSteps);
  list->AddPolyline(curve, kSteps + 1, kSmoothedColor.ToGpuRgba(), 0, 2.5f);

  const auto& samples = inspected.recording.samples;
  const bool hasPressure = !samples.empty() && samples.back().pressure >= 0.0f;
  if (hasPressure) {
    for (const auto& sample : samples) {
      list->AddCircleFilled(onCurve(std::clamp(sample.pressure, 0.0f, 1.0f)), 2.5f,
                            kSampleColor.ToGpuRgba());
    }
    const float now = FindAt(samples, inspected.GetMomentSec()).pressure;
    list->AddCircleFilled(onCurve(std::clamp(now, 0.0f, 1.0f)), 6.0f, kSampleColor.ToGpuRgba());
  }

  const Folio::Brush& brush = inspected.pen.GetBrush();
  if (ImGui::IsItemHovered()) {
    const float raw =
        std::clamp((ImGui::GetIO().MousePos.x - corner.x - kMargin) / inside.x, 0.0f, 1.0f);
    ImGui::SetTooltip("raw %.2f -> %.2f, %.2f mm wide", raw,
                      Folio::StylusDynamics::CalibratePressure(raw, s), GetWidthMm(raw, s, brush));
  }
  ImGui::TextDisabled("Across: raw. Up: after the curve.");
  if (!samples.empty() && !hasPressure) ImGui::TextDisabled("No dots: a mouse has no pressure.");
  ImGui::Text("Width %.2f to %.2f mm", GetWidthMm(0.0f, s, brush), GetWidthMm(1.0f, s, brush));
}

bool ShowPressure(Folio::InkingConfig& s, const Inspected& inspected) {
  ShowPressureCurve(s, inspected);

  auto& c = s.calibration;
  bool changed = Toggle(
      "Enable Pressure Curve", c.enablePressureCurve,
      "Changes the raw pressure of the pen with the three settings below. Off = it is used as the "
      "pen reports it.\n\ncalibration.enablePressureCurve");
  if (c.enablePressureCurve) {
    changed |= Slider("Pressure Gamma", c.pressureGamma, 0.25f, 3.0f, "%.2f",
                      "Bends the curve. Below 1 = a light touch already gives a wide line. Above "
                      "1 = you have to press harder. 1 = straight.\n\ncalibration.pressureGamma");
    changed |= Slider("Pressure Deadzone Min", c.pressureDeadzoneMin, 0.0f, 0.25f, "%.3f",
                      "Raw pressure up to this counts as none. Hides the noise of a pen that "
                      "barely touches.\n\ncalibration.pressureDeadzoneMin");
    changed |= Slider("Pressure Saturation Max", c.pressureSaturationMax, 0.5f, 1.0f, "%.3f",
                      "Raw pressure from this counts as full, so that you do not have to press "
                      "very hard.\n\ncalibration.pressureSaturationMax");
  }

  auto& d = s.dynamics;
  changed |= Slider("minWidthRatio", d.minWidthMultiplier, 0.05f, 1.0f, "%.2f",
                    "Line width at no pressure, as a part of the brush width.\n\n"
                    "dynamics.minWidthMultiplier");
  changed |= Slider("maxWidthRatio", d.maxWidthMultiplier, 0.5f, 4.0f, "%.2f",
                    "Line width at full pressure, as a part of the brush width.\n\n"
                    "dynamics.maxWidthMultiplier");
  return changed;
}

// What changes the width. The settings and the brush each have these switches; both are set.
bool ShowInputs(Folio::InkingConfig& s, Folio::Brush& brush) {
  auto& d = s.dynamics;
  bool changed = false;
  bool pressure = d.usePressure && brush.usePressure;
  if (Toggle("Pressure Thinning", pressure,
             "Pressing harder makes the line wider.\n\n"
             "dynamics.usePressure and Brush::usePressure")) {
    d.usePressure = brush.usePressure = pressure;
    changed = true;
  }
  bool speed = d.useVelocity && brush.useVelocity;
  if (Toggle("Velocity Thinning", speed,
             "Fast strokes get thinner, never wider than normal.\n\n"
             "dynamics.useVelocity and Brush::useVelocity")) {
    d.useVelocity = brush.useVelocity = speed;
    changed = true;
  }
  bool tilt = d.useTilt || brush.useTilt;  // One of them is enough for tilt
  if (Toggle("Tilt", tilt,
             "Leaning the pen makes the line wider, like shading with the side of a pencil.\n\n"
             "dynamics.useTilt and Brush::useTilt")) {
    d.useTilt = brush.useTilt = tilt;
    changed = true;
  }
  changed |= Slider("baseWidth (mm)", brush.widthMm, 0.1f, 13.0f, "%.2f mm",
                    "Before pressure, speed and tilt change it.\n\nBrush::widthMm");
  return changed;
}

// A set of values for speed thinning. The first is tuned by hand with a pen. The second is for a
// mouse, whose measured speed is much less even: it starts to thin above the usual writing speed,
// and averages the speed a little.
struct SpeedPreset {
  const char* name;
  float startSpeed;  // mm/s
  float fullSpeed;   // mm/s
  float minWidthRatio;
  float speedFilterMs;
  float thinningDistanceMm;
  float recoveryDistanceMm;
};
constexpr SpeedPreset kSpeedPresets[] = {
    {"Preset 1 (250 mm/s, 10 mm)", 140.0f, 250.0f, 0.3f, 0.0f, 10.0f, 20.0f},
    {"Preset 2, mouse (350 mm/s, 5 mm)", 200.0f, 350.0f, 0.3f, 15.0f, 5.0f, 20.0f},
};

bool ShowSpeedPresets(Folio::InkingConfig::Dynamics& d) {
  const auto isUsed = [&](const SpeedPreset& p) {
    return d.velocityDeadzoneSpeed == p.startSpeed && d.velocityThinningMaxSpeed == p.fullSpeed &&
           d.velocityMinWidthRatio == p.minWidthRatio && d.speedSmoothingMs == p.speedFilterMs &&
           d.thinningDistanceMm == p.thinningDistanceMm &&
           d.recoveryDistanceMm == p.recoveryDistanceMm;
  };
  const char* current = "Custom";
  for (const SpeedPreset& p : kSpeedPresets) {
    if (isUsed(p)) current = p.name;
  }

  Label("Preset");
  if (!ImGui::BeginCombo("##preset", current)) return false;
  bool changed = false;
  for (const SpeedPreset& p : kSpeedPresets) {
    if (!ImGui::Selectable(p.name, isUsed(p))) continue;
    d.velocityDeadzoneSpeed = p.startSpeed;
    d.velocityThinningMaxSpeed = p.fullSpeed;
    d.velocityMinWidthRatio = p.minWidthRatio;
    d.speedSmoothingMs = p.speedFilterMs;
    d.thinningDistanceMm = p.thinningDistanceMm;
    d.recoveryDistanceMm = p.recoveryDistanceMm;
    changed = true;
  }
  ImGui::EndCombo();
  return changed;
}

// Speeds and distances are as seen on the screen, so zooming in does not change the feel
bool ShowSpeed(Folio::InkingConfig& s) {
  auto& d = s.dynamics;
  bool changed = ShowSpeedPresets(d);
  changed |= Slider("Start Speed", d.velocityDeadzoneSpeed, 0.0f, 300.0f, "%.0f mm/s",
                    "Up to this pen speed the line keeps its full width.\n\n"
                    "dynamics.velocityDeadzoneSpeed");
  changed |= Slider("Full Thinning Speed", d.velocityThinningMaxSpeed, 50.0f, 800.0f, "%.0f mm/s",
                    "From this pen speed the line is at its thinnest. In between it changes "
                    "gradually.\n\ndynamics.velocityThinningMaxSpeed");
  changed |= Slider("Min Width Ratio", d.velocityMinWidthRatio, 0.05f, 1.0f, "%.2f",
                    "The thinnest the line gets, as a part of its normal width.\n\n"
                    "dynamics.velocityMinWidthRatio");
  changed |= Slider("Speed Filter", d.speedSmoothingMs, 0.0f, 100.0f, "%.0f ms",
                    "Averages the pen speed over this time. Raise it if the width flickers. Too "
                    "high = the width reacts late. 0 = off.\n\ndynamics.speedSmoothingMs");
  changed |= Slider("Thinning Distance", d.thinningDistanceMm, 0.2f, 20.0f, "%.1f mm",
                    "How far the pen travels while the line gets thinner. Shorter = reacts "
                    "faster.\n\ndynamics.thinningDistanceMm");
  changed |= Slider("Recovery Distance", d.recoveryDistanceMm, 2.0f, 100.0f, "%.0f mm",
                    "How far it travels while the line gets wide again. Longer = no blobs after "
                    "corners.\n\ndynamics.recoveryDistanceMm");
  return changed;
}

bool ShowStartAndZoom(Folio::InkingConfig& s) {
  auto& d = s.dynamics;
  bool changed = false;
  changed |= Slider("Thin Start", d.startTaperWidths, 0.0f, 8.0f, "%.1f line widths",
                    "Every stroke starts thin, like with a fountain pen, and grows to its width "
                    "over this much of the line. A dot stays a dot. 0 = none.\n\n"
                    "dynamics.startTaperWidths");
  changed |= Slider("Longer For A Fast Pen", d.startTaperMs, 0.0f, 60.0f, "%.0f ms",
                    "For a flick: makes the thin part longer by the way the pen goes in this "
                    "time as it lands. 0 = always equally long.\n\ndynamics.startTaperMs");
  changed |= Slider("Start Width", d.startTaperMinRatio, 0.0f, 1.0f, "%.2f",
                    "How thin it starts, as a part of its width.\n\ndynamics.startTaperMinRatio");
  changed |=
      Slider("Smoothing When Zoomed In", d.zoomedWidthSmoothing, 0.0f, 15.0f, "%.1f line widths",
             "Zoomed in, a change of the width is spread over this much of the line, so "
             "that writing feels the same. It changes nothing at 100 % or less. 0 = "
             "off.\n\ndynamics.zoomedWidthSmoothing");
  return changed;
}

bool ShowTilt(Folio::InkingConfig& s) {
  auto& d = s.dynamics;
  bool changed = false;
  changed |= Slider("Tilt Smoothing", d.tiltSmoothingDistanceMm, 0.0f, 20.0f, "%.1f mm",
                    "How far the pen travels while a change of tilt takes effect. Longer hides "
                    "jitter. 0 = off.\n\ndynamics.tiltSmoothingDistanceMm");
  changed |= Slider("maxTiltWidthMultiplier", d.maxTiltWidthMultiplier, 1.0f, 5.0f, "%.2f",
                    "How many times wider the line is at tiltMaxAngle.\n\n"
                    "dynamics.maxTiltWidthMultiplier");
  changed |= DegreeSlider("tiltDeadzone (deg)", d.tiltDeadzoneRad, 0.0f, 45.0f, "%.1f deg",
                          "Leaning less than this from upright changes nothing, for normal "
                          "writing.\n\ndynamics.tiltDeadzoneRad");
  changed |= DegreeSlider("tiltMaxAngle (deg)", d.tiltMaxAngleRad, 30.0f, 85.0f, "%.1f deg",
                          "From this lean the line has its full tilt width.\n\n"
                          "dynamics.tiltMaxAngleRad");
  return changed;
}

class WidthTab : public Tab {
 private:
  Inspected& m_inspected;
  bool m_showWidth = true;
  bool m_showSmoothed = false;

  // The points the ink on the page is drawn from. A stroke from another tab may be cleaned up.
  [[nodiscard]] const std::vector<Folio::StrokePoint>& GetPoints() const {
    const Recording& r = m_inspected.recording;
    return r.kept.empty() ? r.smoothed : r.kept;
  }

 public:
  explicit WidthTab(Inspected& inspected) : m_inspected(inspected) {}

  [[nodiscard]] const char* GetName() const override { return "Width"; }
  [[nodiscard]] Step GetLastStep() const override { return Step::Width; }

  void ShowSettings() override {
    TunePen(
        m_inspected.pen,
        [&](Folio::InkingConfig& s) {
          Folio::Brush& brush = m_inspected.pen.EditBrush();
          bool changed = ShowInputs(s, brush);
          if (ImGui::CollapsingHeader("Pressure Curve##settings", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ShowPressure(s, m_inspected);
          }
          if (ImGui::CollapsingHeader("Velocity Thinning##settings",
                                      ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ShowSpeed(s);
          }
          if (ImGui::CollapsingHeader("Start And Zoom##settings", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ShowStartAndZoom(s);
          }
          if ((s.dynamics.useTilt || brush.useTilt) &&
              ImGui::CollapsingHeader("Tilt##settings", ImGuiTreeNodeFlags_DefaultOpen)) {
            changed |= ShowTilt(s);
          }
          return changed;
        },
        [](Folio::InkingConfig& s, const Folio::InkingConfig& defaults) {
          const Folio::InkingConfig before = s;
          s.calibration = defaults.calibration;
          s.dynamics = defaults.dynamics;
          CopyPenUpWidth(before, s);
        });
  }

  void ShowMarkButtons() override {
    MarkButton("Radius discs", kWidthColor, m_showWidth);
    MarkButton("Modeled centerline", kSmoothedColor, m_showSmoothed);
  }

  void ShowData() override {
    const Recording& r = m_inspected.recording;
    {
      const double momentSec = m_inspected.GetMomentSec();
      const Folio::StylusInputPoint& sample = FindAt(r.samples, momentSec);
      ValueTable table(9.0f, 9.0f);
      table.Row("Time", "%.0f ms", (momentSec - m_inspected.GetStartSec()) * 1000.0);
      if (sample.pressure < 0.0f)
        table.Row("Pressure", "%s", "none");
      else
        table.Row("Pressure", "%.3f", sample.pressure);
      table.Row("Tilt", "%.0f deg", GetTiltDeg(sample));
      if (!GetPoints().empty()) {
        const Folio::StrokePoint& point = FindAt(GetPoints(), momentSec);
        table.Row("Speed", "%.0f mm/s", point.speed);
        table.Row("Width", "%.3f mm", point.r * 2.0f);
      }
    }
    ShowGraphs(m_inspected, {MakeWidthGraph(m_inspected), MakePressureGraph(m_inspected),
                             MakeSpeedGraph(m_inspected), MakeTiltGraph(m_inspected)});
  }

  void DrawMarks(Screen& screen) override {
    const std::vector<Folio::StrokePoint>& points = GetPoints();
    if (m_showWidth) {
      // Some apart, or they would cover the ink they are compared with
      const Folio::StrokePoint* last = nullptr;
      for (const Folio::StrokePoint& p : points) {
        if (last && Distance(*last, p) < 0.5 * p.r) continue;
        screen.DrawRing(p, p.r, kWidthColor);
        last = &p;
      }
    }
    if (m_showSmoothed) DrawLines(screen, points, kSmoothedColor);
  }
};

}  // namespace

std::unique_ptr<Tab> MakeWidthTab(Inspected& inspected) {
  return std::make_unique<WidthTab>(inspected);
}

}  // namespace Inspector
