// All numbers of the last stroke, and copying them.

#include <imgui.h>

#include <cstdio>
#include <string>

#include "inspector/tabs/tab.hpp"
#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

// Everything as text, to paste into a message or a spreadsheet
std::string MakeReport(const Recording& r, const Latency& latency) {
  std::string text;
  const auto add = [&](const char* format, auto... values) {
    char line[256];
    std::snprintf(line, sizeof(line), format, values...);
    text += line;
  };
  const double startSec = r.samples.front().timestampSec;

  add("Brush %s, %.2f mm, zoom %.2f\n", r.brush.name.c_str(), r.brush.widthMm, r.zoom);
  const Latency::Frame average = latency.GetAverage();
  add("Pen to %s %.2f ms (to app %.2f, work %.2f, drawing %.2f, waiting %.2f), worst %.2f, "
      "%zu frames\n",
      latency.KnowsWaiting() ? "screen" : "drawn", average.GetTotalMs(), average.toAppMs,
      average.workMs, average.drawingMs, average.waitingMs, latency.GetWorstMs(),
      latency.GetFrames().size());
  add("%s", "\nPen samples: ms, x mm, y mm, pressure, tilt x deg, tilt y deg\n");
  for (const Folio::StylusInputPoint& p : r.samples) {
    add("%.2f, %.3f, %.3f, %.3f, %.1f, %.1f\n", (p.timestampSec - startSec) * 1000.0, p.x, p.y,
        p.pressure, p.tiltX * kToDegrees, p.tiltY * kToDegrees);
  }
  for (const auto* points : {&r.smoothed, &r.kept}) {
    add("\n%s points: ms, x mm, y mm, speed mm/s, width mm\n",
        points == &r.smoothed ? "Smoothed" : "Kept");
    for (const Folio::StrokePoint& p : *points) {
      add("%.2f, %.3f, %.3f, %.1f, %.3f\n", (p.timestampSec - startSec) * 1000.0, p.x, p.y, p.speed,
          p.r * 2.0f);
    }
  }
  return text;
}

class StrokeDataTab : public Tab {
 private:
  Inspected& m_inspected;

 public:
  explicit StrokeDataTab(Inspected& inspected) : m_inspected(inspected) {}

  [[nodiscard]] const char* GetName() const override { return "Stroke Data"; }

  void ShowSettings() override {
    const Recording& r = m_inspected.recording;
    ImGui::BeginDisabled(r.samples.empty() || r.isWriting);
    if (ImGui::Button("Copy everything", ImVec2(-1.0f, 0.0f))) {
      ImGui::SetClipboardText(MakeReport(r, m_inspected.latency).c_str());
    }
    ImGui::EndDisabled();
    if (r.samples.empty()) return;

    // Only the rows in sight are made, so a long stroke is no problem
    constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg;
    if (!ImGui::BeginTable("samples", 4, kFlags, ImGui::GetContentRegionAvail())) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    for (const char* name : {"ms", "x mm", "y mm", "press"}) ImGui::TableSetupColumn(name);
    ImGui::TableHeadersRow();
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int>(r.samples.size()));
    while (clipper.Step()) {
      for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
        const Folio::StylusInputPoint& p = r.samples[static_cast<size_t>(i)];
        ImGui::TableNextColumn();
        ImGui::Text("%.0f", (p.timestampSec - m_inspected.GetStartSec()) * 1000.0);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", p.x);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", p.y);
        ImGui::TableNextColumn();
        ImGui::Text("%.2f", p.pressure);
      }
    }
    ImGui::EndTable();
  }

  void ShowData() override {
    const Recording& r = m_inspected.recording;
    {
      const double seconds = r.samples.back().timestampSec - m_inspected.GetStartSec();
      ValueTable table(9.0f, 9.0f);
      table.Row("Time", "%.0f ms", seconds * 1000.0);
      table.Row("Length", "%.1f mm", GetLengthMm(r));
      table.Row("Samples", "%zu", r.samples.size());
      if (seconds > 0.0) {
        table.Row("Per sec", "%.0f", static_cast<double>(r.samples.size() - 1) / seconds);
      }
      table.Row("Points", "%zu", r.smoothed.size());
      table.Row("Kept", "%zu", r.kept.size());
    }
    ShowGraphs(m_inspected, {MakePressureGraph(m_inspected), MakeSpeedGraph(m_inspected),
                             MakeWidthGraph(m_inspected), MakeTiltGraph(m_inspected),
                             MakeSampleGapGraph(m_inspected)});
  }
};

}  // namespace

std::unique_ptr<Tab> MakeStrokeDataTab(Inspected& inspected) {
  return std::make_unique<StrokeDataTab>(inspected);
}

}  // namespace Inspector
