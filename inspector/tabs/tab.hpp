// One subject to inspect, such as the width of the line. A tab shows only what belongs to it: its
// settings on the left, its values and graphs at the bottom, and its marks on the page.
//
// To add a tab: write a class like the one in width_tab.cpp, add its Make function here, and call
// that in app.cpp.

#ifndef FOLIO_INSPECTOR_TAB_HPP_
#define FOLIO_INSPECTOR_TAB_HPP_

#include <memory>

#include "inspector/live_data.hpp"
#include "inspector/screen.hpp"

namespace Inspector {

class Tab {
 public:
  virtual ~Tab() = default;

  [[nodiscard]] virtual const char* GetName() const = 0;

  // The step this tab is about. Later steps are switched off while it is open. With Step::Path a
  // new stroke replaces the last, and only the marks are drawn, not the ink, which would hide them.
  [[nodiscard]] virtual Step GetLastStep() const { return Step::All; }

  // Whether brushes that move by themselves may go on moving, see Playback
  [[nodiscard]] virtual bool PlaysEffects() const { return false; }

  // What the pen does while this tab is open. Null means that it writes.
  [[nodiscard]] virtual Tool* GetTool() { return nullptr; }

  // Whether ShowData and DrawMarks are about the last pen stroke, and so have nothing to show
  // without one
  [[nodiscard]] virtual bool NeedsRecording() const { return true; }

  // On the left
  virtual void ShowSettings() = 0;

  // At the bottom: the buttons that switch the marks, and below them the values and graphs
  virtual void ShowMarkButtons() {}
  virtual void ShowData() = 0;

  // On the page, on top of the ink
  virtual void DrawMarks(Screen&) {}
};

std::unique_ptr<Tab> MakeModelerTab(Inspected& inspected);      // The path: smoothing, prediction
std::unique_ptr<Tab> MakeWidthTab(Inspected& inspected);        // Pressure, speed and tilt
std::unique_ptr<Tab> MakePostProcessTab(Inspected& inspected);  // The clean-up at pen up
std::unique_ptr<Tab> MakeRecognizerTab(Inspected& inspected);   // Shapes
std::unique_ptr<Tab> MakeShapesTab(Inspected& inspected);       // Drawn from a menu, and fills
std::unique_ptr<Tab> MakeBrushesTab(Inspected& inspected);
std::unique_ptr<Tab> MakeStrokeDataTab(Inspected& inspected);  // All numbers, and copying them
std::unique_ptr<Tab> MakeVectorTab(Inspected& inspected);      // The outline for SVG and PDF
std::unique_ptr<Tab> MakeRenderingTab(Inspected& inspected);   // How ink is put on the screen

// ------------------------------------ For use in the tabs ------------------------------------

// Shows settings with `show`, which returns true if one changed, and gives them to the pen.
// `reset` puts the settings of this tab, and no others, back to the defaults it is given.
template <typename Show, typename Reset>
void TunePen(PenTool& pen, Show&& show, Reset&& reset) {
  Folio::InkingConfig settings = pen.GetSettings();
  const bool isReset = pen.ShowTuning();
  if (isReset) reset(settings, Folio::InkingConfig{});
  const bool changed = show(settings);
  if (isReset || changed) pen.SetSettings(settings);
}

// The settings in InkingConfig::dynamics that work at pen up. They belong to the Post-process tab,
// the others to the Width tab.
void CopyPenUpWidth(const Folio::InkingConfig& from, Folio::InkingConfig& to);

// A switch in the color of its marks
void MarkButton(const char* label, Folio::ColorRgba color, bool& isOn);

void DrawLines(Screen& screen, const std::vector<Folio::StrokePoint>& points,
               Folio::ColorRgba color);

template <typename Point>
void DrawDots(Screen& screen, const std::vector<Point>& points, float radiusPx,
              Folio::ColorRgba color) {
  for (const Point& p : points) screen.DrawDot(p, radiusPx, color);
}

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_TAB_HPP_
