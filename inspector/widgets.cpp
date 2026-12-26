#include "inspector/widgets.hpp"

#include <imgui.h>

namespace Inspector {
namespace {

// Explains the control before it, when the pointer rests on it
void ShowHelp(const char* help, ImGuiHoveredFlags delay = ImGuiHoveredFlags_DelayNormal) {
  if (!help || !ImGui::IsItemHovered(delay) || !ImGui::BeginTooltip()) return;
  ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.0f);
  ImGui::TextUnformatted(help);
  ImGui::PopTextWrapPos();
  ImGui::EndTooltip();
}

// Shows that there is an explanation
void HelpMark(const char* help) {
  if (!help) return;
  ImGui::SameLine();
  ImGui::TextDisabled("(?)");
  ShowHelp(help, ImGuiHoveredFlags_None);
}

}  // namespace

void SetStyle(float scale, bool isDark) {
  ImGuiStyle& style = ImGui::GetStyle();
  style = ImGuiStyle();  // ScaleAllSizes would add up
  style.WindowRounding = 0.0f;
  style.FrameRounding = 6.0f;
  style.GrabRounding = 6.0f;
  style.PopupRounding = 6.0f;
  style.WindowBorderSize = 0.0f;
  style.WindowPadding = {14.0f, 12.0f};
  style.FramePadding = {10.0f, 7.0f};
  style.ItemSpacing = {8.0f, 8.0f};
  style.GrabMinSize = 18.0f;
  style.ScaleAllSizes(scale);
  style.FontSizeBase = 16.0f;
  style.FontScaleDpi = scale;

  if (isDark)
    ImGui::StyleColorsDark();
  else
    ImGui::StyleColorsLight();

  // Shades of the two themes, from the window to the control that is pressed
  const auto shade = [&](float dark, float light) {
    const float v = isDark ? dark : light;
    return ImVec4(v, v + 0.005f, v + 0.02f, 1.0f);
  };
  const ImVec4 accent =
      isDark ? ImVec4(0.30f, 0.58f, 1.0f, 1.0f) : ImVec4(0.10f, 0.45f, 0.91f, 1.0f);
  const ImVec4 soft(accent.x, accent.y, accent.z, 0.22f);
  ImVec4* colors = style.Colors;
  colors[ImGuiCol_Text] = shade(0.90f, 0.13f);
  colors[ImGuiCol_TextDisabled] = shade(0.55f, 0.45f);
  colors[ImGuiCol_WindowBg] = shade(0.11f, 0.97f);
  colors[ImGuiCol_PopupBg] = shade(0.14f, 0.98f);
  colors[ImGuiCol_FrameBg] = shade(0.17f, 0.92f);
  colors[ImGuiCol_FrameBgHovered] = shade(0.21f, 0.88f);
  colors[ImGuiCol_FrameBgActive] = shade(0.25f, 0.85f);
  colors[ImGuiCol_Button] = shade(0.17f, 0.92f);
  colors[ImGuiCol_ButtonHovered] = shade(0.23f, 0.87f);
  colors[ImGuiCol_ButtonActive] = shade(0.28f, 0.82f);
  colors[ImGuiCol_SliderGrab] = accent;
  colors[ImGuiCol_SliderGrabActive] = accent;
  colors[ImGuiCol_CheckMark] = accent;
  colors[ImGuiCol_PlotLines] = accent;
  colors[ImGuiCol_Header] = shade(0.17f, 0.92f);
  colors[ImGuiCol_HeaderHovered] = soft;
  colors[ImGuiCol_HeaderActive] = soft;
}

void Label(const char* text) { ImGui::TextUnformatted(text); }

bool Slider(const char* label, float& value, float least, float most, const char* format,
            const char* help, int flags) {
  Label(label);
  ShowHelp(help);
  HelpMark(help);
  ImGui::PushID(label);
  ImGui::SetNextItemWidth(-1.0f);
  const bool changed = ImGui::SliderFloat("##value", &value, least, most, format, flags);
  ShowHelp(help);
  ImGui::PopID();
  return changed;
}

bool Slider(const char* label, int& value, int least, int most, const char* help) {
  Label(label);
  ShowHelp(help);
  HelpMark(help);
  ImGui::PushID(label);
  ImGui::SetNextItemWidth(-1.0f);
  const bool changed = ImGui::SliderInt("##value", &value, least, most);
  ShowHelp(help);
  ImGui::PopID();
  return changed;
}

bool DegreeSlider(const char* label, float& radians, float least, float most, const char* format,
                  const char* help) {
  constexpr float kToDegrees = 57.29578f;
  float degrees = radians * kToDegrees;
  if (!Slider(label, degrees, least, most, format, help)) return false;
  radians = degrees / kToDegrees;
  return true;
}

bool Toggle(const char* label, bool& value, const char* help) {
  const bool changed = ImGui::Checkbox(label, &value);
  ShowHelp(help);
  HelpMark(help);
  return changed;
}

bool ColorPicker(const char* id, Folio::ColorRgba& color) {
  static constexpr Folio::ColorRgba kReady[] = {
      {235, 236, 240, 255}, {24, 26, 32, 255},  {0, 115, 255, 255},
      {230, 60, 60, 255},   {20, 160, 90, 255}, {255, 160, 0, 255},
  };
  const auto toUi = [](const Folio::ColorRgba& c) {
    return ImVec4(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1.0f);
  };

  bool changed = false;
  ImGui::PushID(id);
  const float size = ImGui::GetFrameHeight();
  for (int i = 0; i < IM_ARRAYSIZE(kReady); ++i) {
    ImGui::PushID(i);
    if (ImGui::ColorButton("##ready", toUi(kReady[i]), ImGuiColorEditFlags_NoTooltip,
                           ImVec2(size, size))) {
      color = kReady[i];
      changed = true;
    }
    ImGui::PopID();
    ImGui::SameLine();
  }
  ImVec4 mixed = toUi(color);
  if (ImGui::ColorEdit3("##mix", &mixed.x, ImGuiColorEditFlags_NoInputs)) {
    const auto byte = [](float v) { return static_cast<uint8_t>(v * 255.0f + 0.5f); };
    color = {byte(mixed.x), byte(mixed.y), byte(mixed.z), color.a};
    changed = true;
  }
  ImGui::PopID();
  return changed;
}

}  // namespace Inspector
