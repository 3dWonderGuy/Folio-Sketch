#include "inspector/tabs/performance_tab.hpp"

#include <imgui.h>

#include <algorithm>
#include <fstream>
#include <numeric>
#include <utility>

#ifdef __linux__
#include <unistd.h>
#endif

#include "inspector/widgets.hpp"

namespace Inspector {
namespace {

// All memory this program uses now, in MB. 0 if the system does not tell.
double GetAppMemoryMb() {
#ifdef __linux__
  std::ifstream file("/proc/self/statm");
  double total = 0.0, inUse = 0.0;  // In memory pages
  if (file >> total >> inUse) return inUse * static_cast<double>(sysconf(_SC_PAGESIZE)) / 1e6;
#endif
  return 0.0;
}

// A name on the left and a number on the right
template <typename... Values>
void Row(const char* name, const char* format, Values... values) {
  ImGui::TableNextRow();
  ImGui::TableNextColumn();
  ImGui::TextUnformatted(name);
  ImGui::TableNextColumn();
  ImGui::Text(format, values...);
}

bool BeginRows(const char* id) {
  if (!ImGui::BeginTable(id, 2)) return false;
  ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch);
  ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthFixed);
  return true;
}

}  // namespace

void PerformanceTab::AddFrame(double ms) {
  m_frameMs[m_nextFrame] = static_cast<float>(ms);
  m_nextFrame = (m_nextFrame + 1) % kFrames;
}

bool PerformanceTab::Continue() {
  m_speedTest.Continue();
  return m_speedTest.IsRunning();
}

void PerformanceTab::ShowSettings() {
  ShowLive();
  ShowStressTest();
  ShowSpeedTest();
}

void PerformanceTab::ShowData() {
  {
    const bool knowsWaiting = m_inspected.latency.KnowsWaiting();
    const Latency::Frame average = m_inspected.latency.GetAverage();
    ValueTable table(11.0f, 8.0f);
    table.Row(knowsWaiting ? "Until shown" : "Until drawn", "%.1f ms", average.GetTotalMs());
    table.Row("  To app", "%.1f ms", average.toAppMs);
    table.Row("  Work", "%.1f ms", average.workMs);
    table.Row("  Drawing", "%.1f ms", average.drawingMs);
    if (knowsWaiting)
      table.Row(m_inspected.latency.IsLive() ? "  Refresh" : "  Waiting", "%.1f ms",
                average.waitingMs);
    else
      table.Row("  Waiting", "%s", "unknown");
    table.Row("Worst", "%.1f ms", m_inspected.latency.GetWorstMs());
  }
  ShowGraphs(m_inspected, {MakeLatencyGraph(m_inspected), MakeSampleGapGraph(m_inspected)});
}

void PerformanceTab::ShowLive() {
  const double nowSec = ImGui::GetTime();
  if (nowSec - m_memoryTimeSec > 0.5) {
    m_memoryTimeSec = nowSec;
    m_appMb = GetAppMemoryMb();
    size_t bytes = 0;
    for (const auto& item : m_inspected.page.GetStrokes()) bytes += GetMemoryUse(item->stroke);
    m_inkMb = static_cast<double>(bytes) / 1e6;
  }

#ifndef NDEBUG
  ImGui::TextWrapped("This is a Debug build. It is much slower than a Release build.");
#endif
  ImGui::SeparatorText("Live");
  const float average = std::accumulate(m_frameMs.begin(), m_frameMs.end(), 0.0f) / kFrames;
  const float slowest = *std::max_element(m_frameMs.begin(), m_frameMs.end());
  ImGui::PlotLines("##frames", m_frameMs.data(), kFrames, m_nextFrame, nullptr, 0.0f, 16.7f,
                   ImVec2(0.0f, ImGui::GetFontSize() * 4.0f));
  ImGui::TextDisabled("Last %d frames, 0-16.7 ms", kFrames);
  if (BeginRows("live")) {
    Row("Work per frame", "%.2f ms", average);
    Row("Slowest frame", "%.1f ms", slowest);
    Row("Ink on the page", "%.1f MB", m_inkMb);
    if (m_appMb > 0.0) Row("Whole app", "%.0f MB", m_appMb);
    ImGui::EndTable();
  }
  ImGui::TextWrapped("60 Hz allows 16.7 ms a frame, 120 Hz 8.3 ms.");
  ImGui::TextWrapped("Drawn by %s.", m_inspected.screen.GetPainter().GetChipName());
}

void PerformanceTab::ShowStressTest() {
  ImGui::SeparatorText("Stress test");
  ImGui::TextWrapped("Fill the page, then write, move and zoom. Undo takes it away.");
  const auto add = [&](const char* label, size_t count) {
    if (!ImGui::Button(label, ImVec2(-1.0f, 0.0f))) return;
    // Beside the panel, below what is there already
    Folio::Point2D corner = m_view.ToPage(ImGui::GetWindowWidth(), ImGui::GetWindowPos().y);
    for (const auto& item : m_inspected.page.GetStrokes())
      corner.y = std::max(corner.y, item->bounds.y1);
    m_inspected.page.Begin();
    for (Folio::Stroke& stroke : MakeHandwriting(count, corner, m_inspected.pen.GetBrush(),
                                                 m_inspected.pen.GetSettings())) {
      m_inspected.page.Add(std::move(stroke));
    }
    m_inspected.page.Commit();
  };
  add("Add 1,000 strokes", 1000);
  add("Add 10,000 strokes", 10000);
}

void PerformanceTab::ShowSpeedTest() {
  ImGui::SeparatorText("Speed of the library");
  ImGui::TextWrapped("Uses the brush and settings of the Pen.");
  ImGui::BeginDisabled(m_speedTest.IsRunning());
  if (ImGui::Button(m_speedTest.IsRunning() ? "Running..." : "Run", ImVec2(-1.0f, 0.0f))) {
    m_speedTest.Start(m_inspected.pen.GetBrush(), m_inspected.pen.GetSettings());
  }
  ImGui::EndDisabled();

  if (m_speedTest.GetResults().empty() || !BeginRows("speed")) return;
  for (const SpeedTest::Result& result : m_speedTest.GetResults()) {
    const bool isSlow = result.limit > 0.0 && result.value > result.limit;
    if (isSlow) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.80f, 0.15f, 0.12f, 1.0f));
    Row(result.name, result.format, result.value);
    if (isSlow) ImGui::PopStyleColor();
  }
  ImGui::EndTable();
  ImGui::TextWrapped("Red: longer than one frame at 120 Hz.");
}

}  // namespace Inspector
