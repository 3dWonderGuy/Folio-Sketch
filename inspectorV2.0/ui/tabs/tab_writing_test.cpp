// The Writing Test tab: write in print, then in cursive, and compare the numbers.

#include <imgui.h>

#include <cstdio>
#include <string>

#include "inspectorV2.0/layer_manager.hpp"
#include "inspectorV2.0/ui/inspector_gui.hpp"
#include "inspectorV2.0/writing_test.hpp"

namespace Folio::V2 {

void RenderTabWritingTest(InspectorGui& gui, LayerManager& layerManager, bool& needsRedraw) {
  if (gui.currentWorkspaceTab != 10) return;
  WritingTest& test = layerManager.GetWritingTest();

  // Start and stop
  if (test.IsRunning()) {
    ImGui::Text("Recording %s: %zu strokes",
                test.GetKind() == Handwriting::Print ? "print" : "cursive", test.GetStrokeCount());
    if (ImGui::Button("Stop and show the numbers")) {
      test.Stop(layerManager.GetLiveEngine().GetConfig());
      needsRedraw = true;
    }
  } else {
    ImGui::TextWrapped(
        "Write a few lines the way you normally do, then press Stop. "
        "Do it once in print and once in cursive.");
    const bool startPrint = ImGui::Button("Start print");
    ImGui::SameLine();
    const bool startCursive = ImGui::Button("Start cursive");
    if (startPrint || startCursive) {
      layerManager.ClearDocument();
      test.Start(startPrint ? Handwriting::Print : Handwriting::Cursive);
      needsRedraw = true;
    }
  }

  // The results side by side
  const WritingStats& print = test.GetStats(Handwriting::Print);
  const WritingStats& cursive = test.GetStats(Handwriting::Cursive);
  if (print.strokes + cursive.strokes == 0) return;
  ImGui::Spacing();
  if (ImGui::BeginTable("writing", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
    ImGui::TableSetupColumn("");
    ImGui::TableSetupColumn("Print");
    ImGui::TableSetupColumn("Cursive");
    ImGui::TableHeadersRow();
    const auto cell = [](const WritingStats& stats, const WritingRow& row) {
      ImGui::TableNextColumn();
      if (stats.strokes == 0)
        ImGui::TextUnformatted("-");
      else
        ImGui::Text(row.format, stats.*row.value);
    };
    ImGui::TableNextColumn();
    ImGui::TextUnformatted("Strokes");
    ImGui::TableNextColumn();
    ImGui::Text("%zu", print.strokes);
    ImGui::TableNextColumn();
    ImGui::Text("%zu", cursive.strokes);
    for (const WritingRow& row : GetWritingRows()) {
      ImGui::TableNextColumn();
      ImGui::TextUnformatted(row.label);
      cell(print, row);
      cell(cursive, row);
    }
    ImGui::EndTable();
  }
  ImGui::TextWrapped(
      "Pauses over %.0f s are not counted. Pen up includes smoothing "
      "and simplification.",
      WritingTest::kPauseSec);

  // Only these numbers leave the test, never the handwriting itself
  static bool saved = false;
#if defined(__ANDROID__)
  if (ImGui::Button("Save the numbers")) {
    const std::string report = test.GetReport();
    std::FILE* file =
        std::fopen("/data/data/org.foliosketch.inspector/files/writing_test.txt", "w");
    saved = file && std::fwrite(report.data(), 1, report.size(), file) == report.size();
    if (file) std::fclose(file);
  }
  if (saved) ImGui::TextUnformatted("Saved on the device.");
#else
  if (ImGui::Button("Copy the numbers")) {
    ImGui::SetClipboardText(test.GetReport().c_str());
    saved = true;
  }
  if (saved) ImGui::TextUnformatted("Copied.");
#endif
}

}  // namespace Folio::V2
