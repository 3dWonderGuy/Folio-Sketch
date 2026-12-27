#include "inspector/panel.hpp"

#include <imgui.h>

#include <cstdio>
#include <utility>

namespace Inspector {
namespace {

constexpr ImGuiWindowFlags kFixed = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                                    ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                    ImGuiWindowFlags_NoSavedSettings;

// A button that can be greyed out
bool ActionButton(const char* label, bool enabled) {
  ImGui::BeginDisabled(!enabled);
  const bool pressed = ImGui::Button(label);
  ImGui::EndDisabled();
  return pressed;
}

// A button in the accent color while it is on
bool SwitchButton(const char* label, bool isOn) {
  if (isOn) {
    const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab);
    ImGui::PushStyleColor(ImGuiCol_Button, accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, accent);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 1.0f, 1.0f, 1.0f));
  }
  const bool pressed = ImGui::Button(label);
  if (isOn) ImGui::PopStyleColor(3);
  return pressed;
}

}  // namespace

Tool& Panel::GetTool() const {
  if (m_isErasing && ShowsInk()) return m_eraser;
  if (Tool* tool = m_tabs[m_chosen]->GetTool()) return *tool;
  return m_inspected.pen;
}

void Panel::Show() {
  ShowTabs();
  m_inspected.pen.SetLastStep(m_tabs[m_chosen]->GetLastStep());
  m_inspected.pen.SetKeepsOneStroke(!ShowsInk());
  ShowData();
  ShowSettings();
  m_popupIsOpen = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup);
}

void Panel::ShowTabs() {
  ImGui::SetNextWindowPos({0.0f, 0.0f});
  ImGui::SetNextWindowSize({ImGui::GetIO().DisplaySize.x, 0.0f});
  ImGui::Begin("Tabs", nullptr, kFixed | ImGuiWindowFlags_NoScrollbar);
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;

  // Goes on in the next row where the window is too narrow
  const auto placeFor = [&](const char* label) {
    const float width =
        ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    const float x = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x;
    if (x + width <= right) ImGui::SameLine();
  };

  if (ImGui::Button(m_showSettings ? "<<" : ">>")) m_showSettings = !m_showSettings;
  for (size_t i = 0; i < m_tabs.size(); ++i) {
    placeFor(m_tabs[i]->GetName());
    if (!SwitchButton(m_tabs[i]->GetName(), i == m_chosen)) continue;
    m_chosen = i;
    m_inspected.pointedSec = -1.0;
  }

  // How to look at it
  char zoom[32];
  std::snprintf(zoom, sizeof(zoom), "%.0f%%###Zoom", m_view.zoom * 100.0);
  const char* theme = m_isDark ? "Light" : "Dark";
  const char* data = m_showData ? "Hide data" : "Show data";
  float width = -ImGui::GetStyle().ItemSpacing.x;
  for (const char* label : {static_cast<const char*>(zoom), theme, data}) {
    width += ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f +
             ImGui::GetStyle().ItemSpacing.x;
  }
  if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= right) {
    ImGui::SameLine();
  }
  ImGui::SetCursorScreenPos({right - width, ImGui::GetCursorScreenPos().y});
  if (ImGui::Button(zoom)) {  // Back to 100%
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    m_view.ZoomAt(size.x / 2.0, size.y / 2.0, 1.0 / m_view.zoom);
  }
  ImGui::SameLine();
  if (ImGui::Button(theme)) m_isDark = !m_isDark;
  ImGui::SameLine();
  if (ImGui::Button(data)) m_showData = !m_showData;

  m_topHeight = ImGui::GetWindowHeight();
  ImGui::End();
}

void Panel::ShowData() {
  const ImVec2 window = ImGui::GetIO().DisplaySize;
  m_dataTop = window.y;
  if (!m_showData) return;
  m_dataTop -= ImGui::GetFontSize() * 12.0f;
  ImGui::SetNextWindowPos({0.0f, m_dataTop});
  ImGui::SetNextWindowSize({window.x, window.y - m_dataTop});
  ImGui::Begin("Data", nullptr, kFixed | ImGuiWindowFlags_NoScrollbar);
  Tab& tab = *m_tabs[m_chosen];
  tab.ShowMarkButtons();
  ImGui::NewLine();
  if (tab.NeedsRecording() && m_inspected.recording.samples.empty())
    ImGui::TextDisabled("Write something. Its data appears here while you write.");
  else
    tab.ShowData();
  ImGui::End();
}

void Panel::ShowSettings() {
  m_settingsWidth = 0.0f;
  if (!m_showSettings) return;
  m_settingsWidth = ImGui::GetFontSize() * 21.0f;
  ImGui::SetNextWindowPos({0.0f, m_topHeight});
  ImGui::SetNextWindowSize({m_settingsWidth, m_dataTop - m_topHeight});
  ImGui::Begin("Settings", nullptr, kFixed);
  ShowPageButtons();
  ImGui::Separator();
  ImGui::PushItemWidth(-1.0f);  // As wide as the panel
  m_tabs[m_chosen]->ShowSettings();
  ImGui::PopItemWidth();
  ScrollByDragging();
  ImGui::End();
}

void Panel::ScrollByDragging() {
  // Anywhere but on a control, which uses the drag itself
  if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
    m_isScrolling = ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered();
  } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
    m_isScrolling = false;
  } else if (m_isScrolling) {
    ImGui::SetScrollY(ImGui::GetScrollY() - ImGui::GetIO().MouseDelta.y);
  }
}

void Panel::ShowPageButtons() {
  Page& page = m_inspected.page;
  if (ShowsInk()) {  // Else there is nothing to erase
    if (SwitchButton("Erase", m_isErasing)) m_isErasing = !m_isErasing;
    ImGui::SameLine();
  }
  if (ActionButton("Undo", page.CanUndo())) page.Undo();
  ImGui::SameLine();
  if (ActionButton("Redo", page.CanRedo())) page.Redo();
  ImGui::SameLine();
  if (ActionButton("Clear", !page.IsChanging() && !page.GetStrokes().empty())) {
    page.Begin();
    page.RemoveAll();
    page.Commit();
  }
  if (m_isErasing && ShowsInk()) m_eraser.ShowSettings();
}

void Panel::DrawMarks(Screen& screen) {
  Tab& tab = *m_tabs[m_chosen];
  if (!tab.NeedsRecording()) {
    tab.DrawMarks(screen);
    return;
  }
  if (!m_inspected.IsOnPage()) return;
  tab.DrawMarks(screen);

  // The place that belongs to the moment pointed at in a graph
  if (m_inspected.pointedSec < 0.0) return;
  screen.DrawDot(FindAt(m_inspected.recording.samples, m_inspected.GetMomentSec()), 6.0f,
                 kSampleColor);
}

}  // namespace Inspector
