#include "inspector/tabs/tab.hpp"

namespace Inspector {

void MarkButton(const char* label, Folio::ColorRgba color, bool& isOn) {
  ImGui::PushStyleColor(ImGuiCol_CheckMark, color.ToGpuRgba());
  ImGui::PushStyleColor(ImGuiCol_Text, color.ToGpuRgba());
  ImGui::Checkbox(label, &isOn);
  ImGui::PopStyleColor(2);
  ImGui::SameLine();
}

void CopyPenUpWidth(const Folio::InkingConfig& from, Folio::InkingConfig& to) {
  to.dynamics.enableGaussianRadiusSmoothing = from.dynamics.enableGaussianRadiusSmoothing;
  to.dynamics.radiusSmoothingKernelSigmaMm = from.dynamics.radiusSmoothingKernelSigmaMm;
  to.dynamics.radiusSmoothingPasses = from.dynamics.radiusSmoothingPasses;
  to.dynamics.tailTaperLengthMm = from.dynamics.tailTaperLengthMm;
  to.dynamics.tailTaperPower = from.dynamics.tailTaperPower;
}

void DrawLines(Screen& screen, const std::vector<Folio::StrokePoint>& points,
               Folio::ColorRgba color) {
  for (size_t i = 1; i < points.size(); ++i) screen.DrawLine(points[i - 1], points[i], color);
}

}  // namespace Inspector
