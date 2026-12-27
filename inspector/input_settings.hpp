// What can be tuned about the pen before its samples reach the library.

#ifndef FOLIO_INSPECTOR_INPUT_SETTINGS_HPP_
#define FOLIO_INSPECTOR_INPUT_SETTINGS_HPP_

namespace Inspector {

struct InputSettings {
  // A light hand lets the pen lose contact for a moment, mostly where the line turns. If it is back
  // within this time, the stroke goes on. 0 ends the stroke at once.
  //
  // Measured with a real pen: accidental gaps took 27 to 87 ms, and the next longer one 145 ms. The
  // default is in between, so that quick separate strokes stay separate.
  float joinLiftsMs = 50.0f;
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_INPUT_SETTINGS_HPP_
