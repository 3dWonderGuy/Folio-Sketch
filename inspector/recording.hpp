// Everything about the stroke being written, or the last one: what the pen sent, what the library
// made of it, and how long that took. The pen tool fills it in; the monitor shows it.

#ifndef FOLIO_INSPECTOR_RECORDING_HPP_
#define FOLIO_INSPECTOR_RECORDING_HPP_

#include <memory>
#include <vector>

#include "folio_sketch.hpp"
#include "inspector/page.hpp"

namespace Inspector {

struct Recording {
  bool isWriting = false;  // The pen is still down

  // What went in
  std::vector<Folio::StylusInputPoint> samples;
  Folio::Brush brush;
  float zoom = 1.0f;

  // What came out
  std::vector<Folio::StrokePoint> smoothed;  // The line while writing
  std::vector<Folio::StrokePoint> guess;     // Ahead of the pen. Empty once it lifted.
  std::vector<Folio::StrokePoint> kept;      // After the clean-up at pen up. Empty until then.
  Folio::ShapeDefinition shape;              // If it was snapped to one
  float holdProgress = 0.0f;                 // From 0 to 1, on the way to a snap

  // Time spent in the library
  double allSamplesMs = 0.0;
  double slowestFrameMs = 0.0;
  double penUpMs = 0.0;

  // The finished stroke, once it is on the page
  std::weak_ptr<const PageStroke> onPage;
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_RECORDING_HPP_
