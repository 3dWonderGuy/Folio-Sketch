// The brush, and what its effects cost.

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <numbers>
#include <string>
#include <vector>

#include "inspector/stopwatch.hpp"
#include "inspector/tabs/tab.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

// The shape of the pen tip. A plain pen has no coats, and only a coat has a nib, so it gets one.
bool ShowNib(Folio::Brush& brush, size_t& chosenCoat) {
  // Only lines have a nib
  std::vector<Folio::BrushCoatSpec*> lines;
  for (Folio::BrushCoatSpec& coat : brush.coats) {
    if (coat.paintMethod == Folio::PaintMethod::Line) lines.push_back(&coat);
  }
  if (lines.empty() && !brush.coats.empty()) {
    ImGui::TextDisabled("This brush has no nib.");
    return false;
  }

  if (lines.size() > 1) {
    chosenCoat = std::min(chosenCoat, lines.size() - 1);
    Label("Coat");
    if (ImGui::BeginCombo("##coat", lines[chosenCoat]->name.c_str())) {
      for (size_t i = 0; i < lines.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::Selectable(lines[i]->name.c_str(), i == chosenCoat)) chosenCoat = i;
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
  } else {
    chosenCoat = 0;
  }

  Folio::BrushNib nib = lines.empty() ? Folio::BrushNib{} : lines[chosenCoat]->nib;
  const Folio::NibShape before = nib.shape;
  if (brush.pattern != Folio::StrokePattern::Solid) {
    ImGui::TextDisabled("Broken lines have a round nib.");
    return false;
  }
  bool changed = Choice("Nib shape", nib.shape, {"Round", "Oval", "Square", "Chisel"});
  if (before == Folio::NibShape::Round && nib.shape != before) {
    // As wide as it is thick, a flat nib would look round
    nib.aspectRatio = std::max(nib.aspectRatio, 3.0f);
    nib.angleRad = -std::numbers::pi_v<float> / 4.0f;
  }
  if (nib.shape != Folio::NibShape::Round) {
    changed |= Slider("Width to thickness", nib.aspectRatio, 1.0f, 10.0f, "%.1f : 1");
    changed |= DegreeSlider("Nib angle", nib.angleRad, -90.0f, 90.0f, "%.0f deg",
                            "Its slant on the page.");
    changed |= Toggle("Nib turns with the line", nib.followPath,
                      "Off: it keeps its slant, like a real calligraphy pen.");
  }
  if (nib.shape == Folio::NibShape::Square) {
    changed |= Slider("Round corners", nib.roundness, 0.0f, 1.0f, "%.2f");
  }
  if (!changed) return false;

  constexpr const char* kAdded = "Nib of the plain pen";
  if (lines.empty()) {
    brush.AddCoat(kAdded).nib = nib;
  } else if (nib.shape == Folio::NibShape::Round && lines[chosenCoat]->name == kAdded) {
    brush.coats.clear();
  } else {
    lines[chosenCoat]->nib = nib;
  }
  return true;
}

// The sharp ends, and how much speed matters
bool ShowEnds(Folio::Brush& brush) {
  ImGui::SeparatorText("Ends");
  bool changed = Slider("Sharp start", brush.startPointWidths, 0.0f, 8.0f, "%.1f line widths",
                        "0: the thin start that is set in the Width tab.");
  changed |= Slider("Sharp end", brush.endPointWidths, 0.0f, 8.0f, "%.1f line widths",
                    "Made when the pen lifts. 0: none.");
  changed |= Slider("Thinner when fast", brush.speedThinning, 0.0f, 1.0f, "%.2f",
                    "How much of the thinning by speed from the Width tab this brush uses. 1 is "
                    "all of it.");
  return changed;
}

// The lead of a pencil. Shows nothing for other brushes.
bool ShowLead(Folio::Brush& brush) {
  const auto coat =
      std::ranges::find(brush.coats, Folio::PaintMethod::Lead, &Folio::BrushCoatSpec::paintMethod);
  if (coat == brush.coats.end()) return false;
  Folio::PencilLead& lead = coat->lead;

  ImGui::SeparatorText("Lead");
  bool changed = Slider("Hardness", lead.hardness, 0.0f, 1.0f, "%.2f",
                        "0 is soft: fills the holes in the paper and gets dark fast. 1 is hard: "
                        "stays light, but sharper. 0.5 is an ordinary HB.");
  changed |=
      Slider("Darkness", lead.darkness, 0.1f, 5.0f, "%.2f x",
             "How much graphite it leaves each time it passes.", ImGuiSliderFlags_Logarithmic);
  changed |= Slider("Tip", coat->widthScale, 0.1f, 1.0f, "%.2f x width",
                    "How thick the line of an upright pencil is.");
  changed |= Slider("Side of the lead", lead.sideRatio, 0.0f, 4.0f, "%.1f x width",
                    "How wide it shades when the pen leans all the way.");
  changed |= Slider("Fade across the side", lead.fade, 0.0f, 1.0f, "%.2f",
                    "How much lighter it is far from the tip. 0 is the same all over.");
  changed |= DegreeSlider("Starts to widen at", lead.wideFromRad, 0.0f, 60.0f, "%.0f deg");
  changed |= DegreeSlider("Widest at", lead.widestAtRad, 10.0f, 80.0f, "%.0f deg");
  return changed;
}

// Makes everything that repeats along the line this many times as far apart
void ScaleSpacing(Folio::Brush& brush, float times) {
  for (Folio::BrushCoatSpec& coat : brush.coats) {
    coat.stampGapMm *= times;
    coat.stampGapRatio *= times;
    for (Folio::BrushModulator& rule : coat.modulators) {
      if (rule.source != Folio::ModulatorSource::ArcLength) continue;
      rule.frequency /= times;
      rule.periodInBrushSizes *= times;
    }
  }
}

// Moves everything beside the line this many times as far away from it
void ScaleSpread(Folio::Brush& brush, float times) {
  for (Folio::BrushCoatSpec& coat : brush.coats) {
    for (float* offset : {&coat.lateralOffsetMm, &coat.lateralOffsetRatio, &coat.worldOffsetX,
                          &coat.worldOffsetXRatio, &coat.worldOffsetY, &coat.worldOffsetYRatio}) {
      *offset *= times;
    }
    for (Folio::BrushModulator& rule : coat.modulators) {
      if (rule.target != Folio::ModulatorTarget::LateralOffset &&
          rule.target != Folio::ModulatorTarget::WorldOffsetX &&
          rule.target != Folio::ModulatorTarget::WorldOffsetY) {
        continue;
      }
      rule.amplitude *= times;
      rule.amplitudeRatio *= times;
      rule.bias *= times;
    }
  }
}

class BrushesTab : public Tab {
 private:
  Inspected& m_inspected;

  // Of the brush with this name. Another brush starts again at 1.
  std::string m_brushName;
  float m_spacing = 1.0f;
  float m_spread = 1.0f;
  size_t m_nibCoat = 0;  // Among the coats that have a nib

  // Of the stroke on the page. Measured again when that changes.
  const PageStroke* m_measured = nullptr;
  size_t m_capsules = 0;
  size_t m_coats = 0;
  double m_drawMs = 0.0;

  void Measure(const PageStroke* stroke) {
    if (!stroke || stroke == m_measured) return;
    const Stopwatch watch;
    const Folio::Ink ink = Folio::Draw(stroke->stroke, m_inspected.pen.GetSettings());
    m_drawMs = watch.GetMs();
    m_capsules = ink.capsules.size();
    m_coats = std::max<size_t>(1, ink.coatEnds.size());
    m_measured = stroke;
  }

  bool ShowPattern(Folio::Brush& brush) {
    bool changed = Choice("Line pattern", brush.pattern, {"Solid", "Dashed", "Dotted", "Dash dot"});
    if (brush.coats.empty()) return changed;
    if (brush.pattern != Folio::StrokePattern::Solid) {
      ImGui::TextDisabled("Broken lines are drawn plain,\nwithout the brush's effects.");
      return changed;
    }
    const float spacing = m_spacing, spread = m_spread;
    if (Slider("Pattern spacing", m_spacing, 0.25f, 4.0f, "%.2f x",
               "How far apart stamps and waves are along the line.")) {
      ScaleSpacing(brush, m_spacing / spacing);
      changed = true;
    }
    if (Slider("Pattern spread", m_spread, 0.2f, 3.0f, "%.2f x",
               "How far waves, shadows and side parts are from the line.")) {
      ScaleSpread(brush, m_spread / spread);
      changed = true;
    }
    return changed;
  }

  void ShowMovement(const Folio::Brush& brush) {
    Playback& playback = m_inspected.playback;
    ImGui::SeparatorText("Movement");
    Toggle("Keep playing", playback.EditKeepsPlaying(),
           "On: lights, wobble and snow go on. Off: they come to rest after the pen lifts, as in "
           "an app.");
    if (brush.isAnimated && ImGui::Button("Play again", ImVec2(-1.0f, 0.0f))) {
      playback.PlayAgain(static_cast<double>(SDL_GetTicksNS()) * 1e-9);
    }
    if (!brush.emitsSnow) return;
    Folio::SnowSettings& snow = playback.EditSnow();
    Slider("Snowfall", snow.flakesPerSecPer100Mm, 5.0f, 120.0f, "%.0f flakes/s",
           "From 100 mm of cloud.");
    Slider("Fall speed", snow.fallSpeedMmPerSec, 4.0f, 40.0f, "%.0f mm/s");
    Slider("Side to side", snow.swayMmPerSec, 0.0f, 20.0f, "%.0f mm/s");
    Slider("Flake size", snow.flakeRadiusMm, 0.1f, 2.0f, "%.2f mm");
    Slider("Deepest pile", snow.maxPileMm, 1.0f, 15.0f, "%.1f mm");
  }

 public:
  explicit BrushesTab(Inspected& inspected) : m_inspected(inspected) {}

  [[nodiscard]] const char* GetName() const override { return "Brushes"; }

  [[nodiscard]] bool PlaysEffects() const override { return true; }

  void ShowSettings() override {
    PenTool& pen = m_inspected.pen;
    pen.ShowBrush();
    Folio::Brush& brush = pen.EditBrush();
    if (brush.name != m_brushName) {
      m_brushName = brush.name;
      m_spacing = m_spread = 1.0f;
      m_nibCoat = 0;
    }

    if (brush.isAnimated || brush.emitsSnow) ShowMovement(brush);
    bool changed = ShowLead(brush);
    ImGui::SeparatorText("Pattern");
    changed |= ShowPattern(brush);
    ImGui::SeparatorText("Nib");
    changed |= ShowNib(brush, m_nibCoat);
    changed |= ShowEnds(brush);
    ImGui::SeparatorText("Paper");
    changed |= Slider("Paper grain", brush.grain, 0.0f, 1.0f, "%.2f",
                      "How much of the paper's roughness shows, as with a pencil.");
    if (brush.grain > 0.0f) {
      changed |= Slider("Grain fineness", brush.grainScale, 0.2f, 8.0f, "%.1f to the mm");
    }
    if (changed) pen.SetSettings(pen.GetSettings());  // Draws the last stroke again
  }

  void ShowData() override {
    const Recording& r = m_inspected.recording;
    Measure(r.onPage.lock().get());
    {
      ValueTable table(14.0f, 10.0f);
      table.Row("Capsules", "%zu", m_capsules);
      table.Row("Coats", "%zu", m_coats);
      table.Row("Get the ink", "%.3f ms", m_drawMs);
      table.Row("Slowest frame", "%.3f ms", r.slowestFrameMs);
    }
    ShowGraphs(m_inspected, {MakeWidthGraph(m_inspected)});
  }
};

}  // namespace

std::unique_ptr<Tab> MakeBrushesTab(Inspected& inspected) {
  return std::make_unique<BrushesTab>(inspected);
}

}  // namespace Inspector
