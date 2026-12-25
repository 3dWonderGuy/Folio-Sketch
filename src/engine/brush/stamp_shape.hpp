#pragma once
/**
 * @file src/engine/brush/stamp_shape.hpp
 * @brief A small drawing that a brush stamps along the line: a flag, a note, a snowflake.
 *
 * Shapes are data, so a brush can use any drawing without new code in the library:
 *
 *   StampShape cross;
 *   cross.paths.push_back({{{-0.5f, 0.0f, 0.05f}, {0.5f, 0.0f, 0.05f}}});
 *   cross.paths.push_back({{{0.0f, -0.5f, 0.05f}, {0.0f, 0.5f, 0.05f}}});
 *   brush.AddStampCoat("Crosses", 1.0f, 1.5f, 0.0f).stamps = {cross};
 *
 * Everything is measured in line widths: on a 3 mm line, 0.5 is 1.5 mm. (0, 0) sits on the line.
 * x runs the way the stamp points (the coat's StampDirection) and y is a quarter turn
 * clockwise from it on screen. Pointing along a line drawn to the right, x is right and y is down.
 */

#include <vector>

namespace Folio {

// One corner of the drawing, in line widths.
struct StampPoint {
  float x = 0.0f;
  float y = 0.0f;
  float radius = 0.05f;  // Half the thickness of the drawing here
};

// One line of the drawing, with round ends. A single point is a dot.
struct StampPath {
  std::vector<StampPoint> points;
  bool curved = false;  // Bend smoothly through the points instead of joining them straight
};

// A whole drawing: any number of lines and dots.
struct StampShape {
  std::vector<StampPath> paths;  // Drawn in order. None: this stamp is an empty space.

  // A round dot, as wide as the line.
  static StampShape Dot() { return {{{{{0.0f, 0.0f, 0.5f}}}}}; }

  // A filled triangle with its flat side on the line and its tip `height` ahead.
  static StampShape Triangle(float width, float height) {
    // It is filled by lines that fan out from the tip to the flat side
    constexpr int kLines = 9;
    // Slightly thicker than their spacing, so that no gap shows
    const float radius = 0.5f * width / kLines * 1.15f;
    // How far to either side the outermost line starts
    const float reach = 0.5f * width - radius;
    StampShape shape;
    for (int i = 0; i < kLines; ++i) {
      const float side = -reach + 2.0f * reach * (static_cast<float>(i) + 0.5f) / kLines;
      shape.paths.push_back({{{radius, side, radius}, {height, 0.0f, 0.12f * radius}}});
    }
    return shape;
  }
};

}  // namespace Folio
