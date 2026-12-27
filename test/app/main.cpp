#include "folio_sketch.hpp"

// Writes one short line. Succeeds if there is ink.
int main() {
  Folio::Pen pen;
  Folio::StylusInputPoint sample;
  pen.Down(sample, Folio::Brush{});
  for (int i = 1; i <= 20; ++i) {
    sample.x = i;
    sample.timestampSec = i * 0.01;
    pen.Move(sample);
  }
  return Folio::Draw(pen.Up()).capsules.empty() ? 1 : 0;
}
