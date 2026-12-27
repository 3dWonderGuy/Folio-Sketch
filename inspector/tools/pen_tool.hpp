// Writing. Nearly everything here is Folio::Pen; the rest records what happens for the monitor.

#ifndef FOLIO_INSPECTOR_PEN_TOOL_HPP_
#define FOLIO_INSPECTOR_PEN_TOOL_HPP_

#include <deque>
#include <memory>
#include <vector>

#include "folio_sketch.hpp"
#include "inspector/page.hpp"
#include "inspector/recording.hpp"
#include "inspector/tools/tool.hpp"

namespace Inspector {

// The steps from pen samples to a finished stroke, in order. Each tab tunes one, so it runs that
// step and those before it, but none after it that would change the result.
enum class Step {
  Path,     // The modeler: only a line, without width
  Width,    // Pressure, speed and tilt
  CleanUp,  // Smoother width and fewer points, at pen up
  All,      // Also snapping to a shape. This is what an app gets.
};

class PenTool : public Tool {
 public:
  static constexpr float kStraightenDeg = 6.0f;  // Until it is changed

 private:
  Page& m_page;
  Folio::InkingConfig m_settings;  // As chosen in all tabs together
  Step m_lastStep = Step::All;
  Folio::Pen m_pen;  // Has the settings with the steps after m_lastStep switched off
  std::vector<Folio::Brush> m_brushes;  // To choose from; the first is a plain pen
  size_t m_chosen = 0;
  Folio::Brush m_brush;  // The chosen one, with the changes made in the panel

  // What the pen did, on its way to the library. Held back by the simulated latency.
  struct Action {
    enum class Kind { Down, Move, Lift, Return, Up } kind;
    Folio::StylusInputPoint sample;
    float zoom = 1.0f;
  };
  std::deque<Action> m_waiting;
  float m_latencyMs = 0.0f;
  Folio::StylusInputPoint m_lastSample;

  float m_straightenDeg = kStraightenDeg;
  bool m_keepsOneStroke = false;

  Recording m_recording;
  std::deque<Recording> m_others;  // Of earlier strokes, for when undo brings them back
  bool m_redrawLast = true;        // When a setting or the brush changes
  bool m_isShownLive = false;      // See MakeLiveInk
  bool m_isLifted = false;         // Finished, but the pen may still come back

  void Send(const Action& action);  // Now, or later if there is simulated latency
  void Do(const Action& action);
  void StartStroke(const Folio::StylusInputPoint& sample, float zoom);
  void ContinueStroke(const Folio::StylusInputPoint& sample);
  void FinishStroke();  // On the page, but the change is still open
  void LiftPen();
  void ReturnPen();  // Goes on with the stroke that LiftPen finished
  void OpenPage();   // For the change that the stroke makes

  void RecordProgress();                     // For the marks and graphs
  const Folio::Ink& MakeInk(double nowSec);  // Of the stroke being written

  void ApplySettings();  // To the pen, and to the last stroke if that is switched on

  // Lifts `pen` and records the result
  Folio::Stroke Finish(Folio::Pen& pen);

  // Takes the recording of the stroke that is the newest on the page now, after undo or redo
  void FollowUndo();

  // Makes the last stroke again from its recorded samples, with the brush and settings of now
  void RedrawLastStroke();

 public:
  explicit PenTool(Page& page);
  // The shape adjuster of m_pen refers to this object
  PenTool(const PenTool&) = delete;
  PenTool& operator=(const PenTool&) = delete;

  [[nodiscard]] const Folio::Brush& GetBrush() const { return m_brush; }
  [[nodiscard]] const Folio::InkingConfig& GetSettings() const { return m_settings; }
  [[nodiscard]] const Recording& GetRecording() const { return m_recording; }

  // Settings and brush. A change also redraws the last stroke, if that is switched on.
  void SetSettings(const Folio::InkingConfig& settings);
  [[nodiscard]] Folio::Brush& EditBrush() { return m_brush; }  // Then call SetSettings

  // Leaves out the steps after this one. The settings themselves stay as they are.
  void SetLastStep(Step step);

  // If on, a new stroke takes the place of everything on the page
  void SetKeepsOneStroke(bool keepsOne) { m_keepsOneStroke = keepsOne; }

  // Turns a snapped shape level, upright or diagonal if it is this close, degrees. 0 is off.
  [[nodiscard]] float& EditStraightenDeg() { return m_straightenDeg; }

  // Holds every pen sample back for this long, to feel how a slower screen or pen would be
  [[nodiscard]] float& EditSimulatedLatencyMs() { return m_latencyMs; }
  // Passes on what has waited long enough. Call it on every frame. Returns true if more waits.
  bool Continue(double nowSec);

  // The controls that go with all settings. Returns true if the reset button was pressed.
  bool ShowTuning();
  void ShowBrush();  // The brush itself

  // The stroke as it is now, for LiveInk to put straight on the screen. Draw then leaves it out.
  // Null if the pen is up.
  const Folio::Ink* MakeLiveInk(double nowSec);
  // Whether a stroke is being written, and is shown that way. With simulated latency it goes on for
  // a while after the real pen has lifted.
  [[nodiscard]] bool IsShownLive() const { return m_isShownLive && m_pen.IsDown(); }
  // The stroke that was written last, once it is on the page. Null while writing.
  [[nodiscard]] std::shared_ptr<const PageStroke> GetFinished() const;
  // The brush of the stroke being written
  [[nodiscard]] const Folio::Brush& GetLiveBrush() const { return m_recording.brush; }

  [[nodiscard]] const char* GetName() const override { return "Pen"; }
  void Down(const Folio::StylusInputPoint& sample, double zoom) override;
  void Move(const Folio::StylusInputPoint& sample) override;
  void Up() override;
  void Cancel() override;
  void Lift() override;
  void Return() override;
  void Draw(Screen& screen, Folio::Point2D pointer, double nowSec) override;
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_PEN_TOOL_HPP_
