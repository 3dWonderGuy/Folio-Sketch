// The one place that talks to Google's ink stroke modeler.
//
//   pen sample -> InkPhysicsBridge -> modeler -> smoothed points and predicted points
//
// InkEngine hands it pen samples (mm, seconds) and settings, and gets the modeler's results back.
// Nothing else in the library needs to know the modeler's own types.

#ifndef FOLIO_ENGINE_PHYSICS_INK_PHYSICS_BRIDGE_HPP_
#define FOLIO_ENGINE_PHYSICS_INK_PHYSICS_BRIDGE_HPP_

#include <memory>
#include <vector>

#include "core/ink_config.hpp"
#include "core/ink_stroke_data.hpp"

// Declared here so that including this file does not pull in the modeler's headers
namespace ink::stroke_model {
class StrokeModeler;
struct Result;
}  // namespace ink::stroke_model

namespace Folio {

// Wraps one stroke modeler. InkEngine owns one and calls it for every pen sample.
//
// Samples and results are in mm on the page, but the modeler itself works in mm on the screen. So
// its limits on speed and distance fit the hand, and writing feels the same at every zoom.
class InkPhysicsBridge {
 private:
  std::unique_ptr<ink::stroke_model::StrokeModeler> m_modeler;  // Google's modeler, never null
  float m_zoom = 1.0f;  // Of this stroke: mm on the screen to a mm on the page

 public:
  InkPhysicsBridge();
  ~InkPhysicsBridge();  // In the .cpp file, where the modeler's full type is known

  // One modeler per engine: it holds the state of the stroke being drawn
  InkPhysicsBridge(const InkPhysicsBridge&) = delete;
  InkPhysicsBridge& operator=(const InkPhysicsBridge&) = delete;

  // Hands the smoothing and prediction settings to the modeler. This also restarts it, so call it
  // between strokes. If the modeler rejects them, it is set up again with its simplest predictor.
  void UpdateConfig(const InkingConfig& config);

  // Forgets the last stroke and keeps the settings. Call before each new stroke, with the zoom it
  // is written at (above 0).
  void Reset(float zoom);

  // Pen down, pen moved, pen lifted. Each replaces outResults with the smoothed points that the
  // sample produced, which may be none or several. False if the modeler refused the sample, for
  // example because its time went backwards.
  bool ProcessTouchDown(const StylusInputPoint& pt,
                        std::vector<ink::stroke_model::Result>& outResults);
  bool ProcessMotion(const StylusInputPoint& pt,
                     std::vector<ink::stroke_model::Result>& outResults);
  bool ProcessTouchUp(const StylusInputPoint& pt,
                      std::vector<ink::stroke_model::Result>& outResults);

  // Where the line is expected to go next. It does not change the stroke. False if there is no
  // prediction to draw.
  bool Predict(std::vector<ink::stroke_model::Result>& outPredictions);
};

}  // namespace Folio

#endif  // FOLIO_ENGINE_PHYSICS_INK_PHYSICS_BRIDGE_HPP_
