// The user interface: tabs on top, one for each thing to inspect. The chosen tab shows its settings
// on the left and its live data along the bottom. The left, because a right hand would cover the
// other side while writing.

#ifndef FOLIO_INSPECTOR_PANEL_HPP_
#define FOLIO_INSPECTOR_PANEL_HPP_

#include <imgui.h>

#include <algorithm>
#include <memory>
#include <vector>

#include "folio_backends/common/front_layer.hpp"
#include "inspector/live_data.hpp"
#include "inspector/tabs/tab.hpp"
#include "inspector/tools/eraser_tool.hpp"
#include "inspector/view.hpp"

namespace Inspector {

class Panel {
 private:
  Inspected& m_inspected;
  EraserTool& m_eraser;
  View& m_view;
  std::vector<std::unique_ptr<Tab>> m_tabs;  // In the order of their buttons
  size_t m_chosen = 0;

  bool m_isErasing = false;
  bool m_showSettings = true;
  bool m_showData = true;
  bool m_isDark = true;

  // As of the last frame, in pixels
  float m_topHeight = 0.0f;
  float m_settingsWidth = 0.0f;
  float m_dataTop = 1e9f;
  bool m_popupIsOpen = false;

  bool m_isScrolling = false;  // By dragging the settings, as on a touch screen

  void ShowTabs();
  void ShowSettings();
  void ShowPageButtons();
  void ScrollByDragging();
  void ShowData();

 public:
  Panel(Inspected& inspected, EraserTool& eraser, View& view)
      : m_inspected(inspected), m_eraser(eraser), m_view(view) {}

  void AddTab(std::unique_ptr<Tab> tab) { m_tabs.push_back(std::move(tab)); }

  void Show();
  void DrawMarks(Screen& screen);

  // What the pen does now
  [[nodiscard]] Tool& GetTool() const;
  [[nodiscard]] bool IsDark() const { return m_isDark; }
  [[nodiscard]] bool ShowsInk() const { return m_tabs[m_chosen]->GetLastStep() != Step::Path; }

  [[nodiscard]] bool PlaysEffects() const { return m_tabs[m_chosen]->PlaysEffects(); }

  // The part of the window beside the panel
  [[nodiscard]] Folio::Backends::PixelBox GetPageBox() const {
    const ImGuiIO& io = ImGui::GetIO();
    const auto toPixel = [](float value, float scale) { return static_cast<int>(value * scale); };
    return {toPixel(m_settingsWidth, io.DisplayFramebufferScale.x),
            toPixel(m_topHeight, io.DisplayFramebufferScale.y),
            toPixel(io.DisplaySize.x, io.DisplayFramebufferScale.x),
            toPixel(std::min(m_dataTop, io.DisplaySize.y), io.DisplayFramebufferScale.y)};
  }

  // True if this place is on the panel, so that the pen should not draw there
  [[nodiscard]] bool Covers(float xPx, float yPx) const {
    return m_popupIsOpen || yPx < m_topHeight || xPx < m_settingsWidth || yPx > m_dataTop;
  }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_PANEL_HPP_
