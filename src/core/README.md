# Core (`src/core`)

The basic types and settings that the rest of the library is built on. Nothing here draws, and
nothing here depends on another part of the library, a graphics library or an operating system.

| File | What it does |
|---|---|
| `ink_stroke_data.hpp` | Points, colors, pen samples (`StylusInputPoint`), ink points (`StrokePoint`), infill styles |
| `ink_config.hpp` | Every setting of the engine, in one struct: `InkingConfig` |
| `shape_types.hpp` | What the shape recognizer answers with |
| `shape_geometry.hpp` | A shape as numbers (`ShapeDefinition`), and the functions that turn it into points |
| `stroke_collision.hpp` | Eraser tools: was a stroke touched, and what is left after a partial erase |
| `segment_math.hpp` | The nearest spot on a line to a point, used by erasing, shapes, fills and snow |

The code behind `shape_geometry.hpp` is in `src/engine/shapes/`.

## Units

- Positions and sizes are world millimeters: the units of the document, whatever the zoom.
- "On-screen mm" in the settings is world mm times the zoom: how far the hand really moved.
- Times are seconds, unless the name ends in `Ms`. Angles are radians, unless it ends in `Deg`.
- x grows to the right and y grows downwards.

## Erasing

The app decides which strokes to test and when, and calls `Folio::Touches` or `Folio::Erase`
(`src/folio_sketch.hpp`). Both go by the ink that the brush really draws.

`stroke_collision.hpp` has simpler tools that know only the line and its width, not the brush:

1. `InkEngine::BuildHitTestSegments` turns a stroke into straight pieces.
2. `StrokeCollisionEngine::HitTestStrokeSwept` says whether the eraser touched any of them on its way
   from its last position to this one, so a fast eraser does not jump over a line.
3. `StrokeSlicer::SliceSegments` cuts out the erased part and returns the runs that are left.
