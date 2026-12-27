// Brushes that move by themselves: lights that blink, paint that drips, snow that falls from a
// cloud. Decides which strokes move at this moment, and what they look like.
//
// Without it they come to rest soon after the pen lifts, as in an app. The Brushes tab can keep
// them going.

#ifndef FOLIO_INSPECTOR_PLAYBACK_HPP_
#define FOLIO_INSPECTOR_PLAYBACK_HPP_

#include <cstdint>

#include "engine/effects/snow_simulation.hpp"
#include "folio_sketch.hpp"
#include "inspector/page.hpp"

namespace Inspector {

class Playback {
 private:
  bool m_isOn = false;  // Only while the Brushes tab is open
  bool m_keepsPlaying = true;
  double m_againSec = -1.0;  // When "Play again" was pressed; negative if it was not

  Folio::SnowSimulation m_snow;
  uint64_t m_snowPage = 0;  // The version of the page that the snow falls on
  bool m_hasClouds = false;
  double m_snowSec = 0.0;  // When the snow last moved

  [[nodiscard]] double TimeFor(const Folio::Stroke& stroke, double nowSec) const;
  void FindClouds(const Page& page);

 public:
  void SetIsOn(bool isOn) { m_isOn = isOn; }
  [[nodiscard]] bool& EditKeepsPlaying() { return m_keepsPlaying; }
  void PlayAgain(double nowSec) { m_againSec = nowSec; }
  [[nodiscard]] Folio::SnowSettings& EditSnow() { return m_snow.settings; }

  // Whether the stroke has to be drawn again on every frame, and its ink at this moment
  [[nodiscard]] bool IsMoving(const Folio::Stroke& stroke, double nowSec) const;
  [[nodiscard]] Folio::Ink Draw(const Folio::Stroke& stroke, double nowSec,
                                const Folio::InkingConfig& settings) const;

  // Lets the snow fall on, and returns it. Empty if there is no cloud on the page.
  [[nodiscard]] Folio::Ink MoveSnow(const Page& page, double nowSec);
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_PLAYBACK_HPP_
