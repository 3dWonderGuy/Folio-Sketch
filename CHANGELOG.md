# Changelog

Newest version on top.

## 1.0.0-beta.1 (not released yet)

The first release with the API planned for 1.0.

### Breaking

- `folio_sketch.hpp` is rewritten. Code written for 0.3.0 needs updating: see
  [Use it in your app](docs/03_INTEGRATION_GUIDE.md).
- The paint and raster brushes of 0.3.0 are experimental and not part of the public API.

### What it does

- One header, a few types: `Pen`, `Stroke`, `Ink`, `Brush`
- Smoothing, prediction, and width from pressure, speed and tilt
- 17 ready-made brushes; build your own and save them as text
- Hold the pen still to turn a stroke into a clean shape
- Fills: color, gradient, hatching, dots and paint bucket
- Zoomed out, `Draw` with a `DrawDetail` leaves out detail that is too small to see
- Eraser for whole strokes or parts of them
- Outlines for SVG and PDF export
- SVG paths can be read back, as strokes or as shapes to fill
- Renderers for OpenGL, SDL GPU, and low-latency Android
- New inspector with a [guide](docs/04_INSPECTOR_GUIDE.md), and a small example app

### Fixed

- The eraser reaches all the ink a brush draws, such as the edge of a highlighter or a shadow
- The library builds in an app that does not use SDL3. `folio_backends` is left out then
- Thin, light strokes no longer get a big dot at their start when the pen lifts
- Fills no longer miss a corner where two sides of the outlines overlap (newer libtess2)
- While writing, a stroke starts thin and grows, instead of starting as a dot that shrinks. A pen that
  rests where it touched down still makes a dot

### Known limits

- The Snow Cloud brush draws its cloud, but the falling snow is not in the public API yet
- After a cut, brushes with separate parts, such as Music Staff, lay out their pattern again on each
  piece, so the parts can shift
- `Touches` and `Erase` work out the ink of the stroke each time. Keep each stroke's `GetBounds`, and
  skip strokes that are far away

### Platforms

- Linux and Android: used and tested
- Windows and macOS: build and pass their tests, not yet tried by hand
- iPad: the library compiles, not yet tried

## Earlier versions

See the [releases page](https://github.com/3dWonderGuy/Folio-Sketch/releases).
