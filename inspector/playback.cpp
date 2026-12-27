#include "inspector/playback.hpp"

#include <algorithm>

namespace Inspector {

// After "Play again" a stroke lives in the past, starting when its first point was drawn
double Playback::TimeFor(const Folio::Stroke& stroke, double nowSec) const {
  if (!m_isOn || m_againSec < stroke.endTimeSec || stroke.points.empty()) return nowSec;
  return stroke.points.front().timestampSec + (nowSec - m_againSec);
}

bool Playback::IsMoving(const Folio::Stroke& stroke, double nowSec) const {
  if (!stroke.brush.isAnimated) return false;
  if (m_isOn && m_keepsPlaying) return true;
  const double timeSec = TimeFor(stroke, nowSec);
  return timeSec < stroke.endTimeSec || Folio::IsMoving(stroke, timeSec);
}

Folio::Ink Playback::Draw(const Folio::Stroke& stroke, double nowSec,
                          const Folio::InkingConfig& settings) const {
  const double timeSec = TimeFor(stroke, nowSec);
  if (!(m_isOn && m_keepsPlaying) && timeSec >= stroke.endTimeSec) {
    return Folio::Draw(stroke, timeSec, settings);
  }
  // As if the pen lifts at this very moment, so nothing has begun to come to rest
  Folio::Stroke unfinished = stroke;
  unfinished.endTimeSec = timeSec;
  return Folio::Draw(unfinished, timeSec, settings);
}

// Clouds let snow go, and all other ink catches it
void Playback::FindClouds(const Page& page) {
  m_snowPage = page.GetVersion();
  const auto& strokes = page.GetStrokes();
  m_hasClouds = std::any_of(strokes.begin(), strokes.end(),
                            [](const auto& item) { return item->stroke.brush.emitsSnow; });
  m_snow.BeginScene();
  if (m_hasClouds) {
    for (const auto& item : strokes) {
      const Folio::Stroke& stroke = item->stroke;
      if (stroke.brush.emitsSnow) {
        m_snow.AddCloud(stroke.points, 1.4f * stroke.brush.widthMm);  // From its lower edge
        continue;
      }
      for (const Folio::CapsuleInstance& c : Folio::Draw(stroke).capsules) {
        m_snow.AddSolid({c.pointA.x, c.pointA.y}, {c.pointB.x, c.pointB.y},
                        std::max(c.radii.x, c.radii.y));
      }
    }
  }
  m_snow.EndScene();
  if (!m_hasClouds) m_snow.Clear();
}

Folio::Ink Playback::MoveSnow(const Page& page, double nowSec) {
  Folio::Ink ink;
  if (!m_isOn || !m_keepsPlaying) return ink;
  if (page.GetVersion() != m_snowPage) FindClouds(page);
  if (!m_hasClouds) return ink;

  constexpr double kLongestStepSec = 0.1;  // After a pause it goes on, and does not catch up
  m_snow.Step(std::clamp(nowSec - m_snowSec, 0.0, kLongestStepSec));
  m_snowSec = nowSec;
  m_snow.BuildInstances(ink.capsules);
  return ink;
}

}  // namespace Inspector
