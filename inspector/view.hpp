// Which part of the page is on the screen. Everything else in the app works in millimeters on the
// page; only this turns them into pixels and back.

#ifndef FOLIO_INSPECTOR_VIEW_HPP_
#define FOLIO_INSPECTOR_VIEW_HPP_

#include <algorithm>

#include "folio_sketch.hpp"

namespace Inspector {

struct View {
  Folio::Point2D corner;      // The place on the page at the top left of the window, mm
  double zoom = 1.0;          // 2 shows everything twice as large
  double pixelsPerMm = 3.78;  // At zoom 1, so that a millimeter is about a real one

  [[nodiscard]] double Scale() const { return zoom * pixelsPerMm; }

  [[nodiscard]] Folio::Point2D ToPage(double xPx, double yPx) const {
    return {corner.x + xPx / Scale(), corner.y + yPx / Scale()};
  }

  void Pan(double dxPx, double dyPx) {
    corner.x -= dxPx / Scale();
    corner.y -= dyPx / Scale();
  }

  bool operator==(const View& other) const {
    return corner.x == other.corner.x && corner.y == other.corner.y && Scale() == other.Scale();
  }

  // Zooms while the place under the pointer stays where it is
  void ZoomAt(double xPx, double yPx, double factor) {
    const Folio::Point2D before = ToPage(xPx, yPx);
    zoom = std::clamp(zoom * factor, 0.05, 50.0);
    const Folio::Point2D after = ToPage(xPx, yPx);
    corner.x += before.x - after.x;
    corner.y += before.y - after.y;
  }
};

}  // namespace Inspector

#endif  // FOLIO_INSPECTOR_VIEW_HPP_
