#include "inspector/live_data.hpp"

#include <cmath>
#include <cstdio>

namespace Inspector {
namespace {

// Returns the moment pointed at, or -1
double ShowGraph(const Graph& graph, ImVec2 size, float durationSec, double pointedSec) {
  float top = graph.least;
  for (const Graph::Line& line : graph.lines) {
    for (const ImVec2& p : line.points) top = std::max(top, p.y);
  }

  const ImVec2 corner = ImGui::GetCursorScreenPos();
  const ImVec2 end(corner.x + size.x, corner.y + size.y);
  ImGui::InvisibleButton(graph.title, size);
  const bool isPointed = ImGui::IsItemHovered();

  ImDrawList* list = ImGui::GetWindowDrawList();
  list->AddRectFilled(corner, end, ImGui::GetColorU32(ImGuiCol_FrameBg), 6.0f);
  list->PushClipRect(corner, end, true);

  const float titleHeight = ImGui::GetTextLineHeight() + 6.0f;
  const auto place = [&](const ImVec2& p) {
    return ImVec2(corner.x + p.x / durationSec * size.x,
                  end.y - 3.0f - p.y / top * (size.y - titleHeight - 6.0f));
  };
  for (const Graph::Line& line : graph.lines) {
    if (line.points.empty()) continue;
    ImVec2 last = place(line.points.front());
    for (const ImVec2& p : line.points) {
      const ImVec2 next = place(p);
      if (std::abs(next.x - last.x) + std::abs(next.y - last.y) < 0.5f) continue;  // Not visible
      list->AddLine(last, next, line.color.ToGpuRgba(), 1.5f);
      last = next;
    }
  }
  if (pointedSec >= 0.0) {
    const float x = corner.x + static_cast<float>(pointedSec) / durationSec * size.x;
    list->AddLine({x, corner.y}, {x, end.y}, ImGui::GetColorU32(ImGuiCol_TextDisabled));
  }

  char highest[32];
  std::snprintf(highest, sizeof(highest), graph.format, top);
  list->AddText({corner.x + 6.0f, corner.y + 3.0f}, ImGui::GetColorU32(ImGuiCol_Text), graph.title);
  const float highestWidth = ImGui::CalcTextSize(highest).x;
  if (ImGui::CalcTextSize(graph.title).x + highestWidth + 18.0f < size.x) {
    list->AddText({end.x - 6.0f - highestWidth, corner.y + 3.0f},
                  ImGui::GetColorU32(ImGuiCol_TextDisabled), highest);
  }
  list->PopClipRect();

  if (!isPointed) return -1.0;
  return std::clamp((ImGui::GetIO().MousePos.x - corner.x) / size.x, 0.0f, 1.0f) * durationSec;
}

template <typename Point, typename GetValue>
Graph::Line MakeLine(Folio::ColorRgba color, const std::vector<Point>& points, double startSec,
                     GetValue&& getValue) {
  Graph::Line line{color, {}};
  line.points.reserve(points.size());
  for (const Point& p : points) {
    line.points.emplace_back(static_cast<float>(p.timestampSec - startSec),
                             static_cast<float>(getValue(p)));
  }
  return line;
}

}  // namespace

bool Inspected::IsOnPage() const {
  if (recording.isWriting) return true;
  const auto& strokes = page.GetStrokes();  // Nearly always the last one
  return !recording.samples.empty() &&
         std::find(strokes.rbegin(), strokes.rend(), recording.onPage.lock()) != strokes.rend();
}

double Distance(const Folio::Point2D& a, const Folio::Point2D& b) {
  return std::hypot(b.x - a.x, b.y - a.y);
}

float GetTiltDeg(const Folio::StylusInputPoint& p) {
  return std::hypot(p.tiltX, p.tiltY) * kToDegrees;
}

double GetLengthMm(const Recording& recording) {
  double length = 0.0;
  for (size_t i = 1; i < recording.samples.size(); ++i) {
    length += Distance(recording.samples[i - 1], recording.samples[i]);
  }
  return length;
}

ValueTable::ValueTable(float nameWidth, float valueWidth) {
  const float letter = ImGui::CalcTextSize("0").x;
  const float gap = ImGui::GetStyle().CellPadding.x * 4.0f;
  const ImVec2 size(letter * (nameWidth + valueWidth) + gap, 0.0f);
  // Two tables in one bar differ in where they start
  ImGui::PushID(static_cast<int>(ImGui::GetCursorPosX()));
  m_isOpen = ImGui::BeginTable("values", 2, ImGuiTableFlags_SizingFixedFit, size);
  if (!m_isOpen) return;
  ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed, letter * nameWidth);
  ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthFixed, letter * valueWidth);
}

ValueTable::~ValueTable() {
  if (m_isOpen) ImGui::EndTable();
  ImGui::PopID();
  ImGui::SameLine();
}

Graph MakePressureGraph(const Inspected& i) {
  const auto get = [](const auto& p) { return std::max(0.0f, p.pressure); };
  return {"Pressure",
          "%.2f",
          1.0f,
          {MakeLine(kSampleColor, i.recording.samples, i.GetStartSec(), get),
           MakeLine(kSmoothedColor, i.recording.smoothed, i.GetStartSec(), get)}};
}

Graph MakeSpeedGraph(const Inspected& i) {
  const auto& samples = i.recording.samples;
  Graph::Line sent{kSampleColor, {}};
  for (size_t n = 1; n < samples.size(); ++n) {
    const double gapSec = samples[n].timestampSec - samples[n - 1].timestampSec;
    if (gapSec <= 0.0) continue;
    sent.points.emplace_back(static_cast<float>(samples[n].timestampSec - i.GetStartSec()),
                             static_cast<float>(Distance(samples[n - 1], samples[n]) / gapSec));
  }
  return {"Speed",
          "%.0f mm/s",
          1.0f,
          {std::move(sent), MakeLine(kSmoothedColor, i.recording.smoothed, i.GetStartSec(),
                                     [](const auto& p) { return p.speed; })}};
}

Graph MakeWidthGraph(const Inspected& i) {
  const auto get = [](const auto& p) { return p.r * 2.0f; };
  return {"Width",
          "%.2f mm",
          0.1f,
          {MakeLine(kSmoothedColor, i.recording.smoothed, i.GetStartSec(), get),
           MakeLine(kKeptColor, i.recording.kept, i.GetStartSec(), get)}};
}

Graph MakeTiltGraph(const Inspected& i) {
  const auto get = [](const auto& p) { return GetTiltDeg(p); };
  return {"Tilt",
          "%.0f deg",
          1.0f,
          {MakeLine(kSampleColor, i.recording.samples, i.GetStartSec(), get),
           MakeLine(kSmoothedColor, i.recording.smoothed, i.GetStartSec(), get)}};
}

Graph MakeBehindGraph(const Inspected& i) {
  Graph graph{"Spring lag", "%.1f mm", 1.0f, {}};
  if (i.recording.smoothed.empty()) return graph;
  graph.lines.push_back(
      MakeLine(kSmoothedColor, i.recording.samples, i.GetStartSec(), [&](const auto& sample) {
        return Distance(sample, FindAt(i.recording.smoothed, sample.timestampSec));
      }));
  return graph;
}

Graph MakeSampleGapGraph(const Inspected& i) {
  const auto& samples = i.recording.samples;
  Graph::Line gaps{kSampleColor, {}};
  for (size_t n = 1; n < samples.size(); ++n) {
    gaps.points.emplace_back(
        static_cast<float>(samples[n].timestampSec - i.GetStartSec()),
        static_cast<float>((samples[n].timestampSec - samples[n - 1].timestampSec) * 1000.0));
  }
  return {"Sample gap", "%.0f ms", 1.0f, {std::move(gaps)}};
}

Graph MakeLatencyGraph(const Inspected& i) {
  Graph::Line total{kGuessColor, {}};
  for (const Latency::Frame& f : i.latency.GetFrames()) {
    total.points.emplace_back(static_cast<float>(f.sampleSec - i.GetStartSec()),
                              static_cast<float>(f.GetTotalMs()));
  }
  return {"Latency", "%.0f ms", 1.0f, {std::move(total)}};
}

void ShowGraphs(Inspected& inspected, const std::vector<Graph>& graphs) {
  const float count = static_cast<float>(graphs.size());
  const float gap = ImGui::GetStyle().ItemSpacing.x;
  const ImVec2 room = ImGui::GetContentRegionAvail();
  const ImVec2 size(std::max(60.0f, (room.x - gap * (count - 1.0f)) / count),
                    std::max(40.0f, room.y));
  const float duration =
      std::max(0.001f, static_cast<float>(inspected.recording.samples.back().timestampSec -
                                          inspected.GetStartSec()));

  ImGui::PushID("graphs");  // Some have the same name as a mark
  double pointed = -1.0;
  for (const Graph& graph : graphs) {
    pointed = std::max(pointed, ShowGraph(graph, size, duration, inspected.pointedSec));
    ImGui::SameLine();
  }
  ImGui::NewLine();
  ImGui::PopID();
  inspected.pointedSec = pointed;
}

}  // namespace Inspector
