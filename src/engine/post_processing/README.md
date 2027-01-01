# Clean-up and shapes (`src/engine/post_processing`)

What happens to a stroke when the pen lifts, and how a drawing is recognized as a shape.

```
pen up -> even out the width -> drop unneeded points -> stored stroke
                                                             |
                          each time it is drawn: smooth curve through the points

pen held still -> recognize the shape -> clean outline
```

| File | What it does |
|---|---|
| `stroke_post_processor` | `SmoothRadiiGaussian` evens out bumps in the width. `Simplify` drops points that add nothing |
| `curve_smoothing` | `SmoothCurves` joins the points that are left with a curve, so round parts stay round |
| `visible_detail` | `DropUnseenPoints` leaves out what is too small to see when a stroke is drawn small |
| `shape_recognizer` | Start here for shapes: which shape is this drawing? |
| `shape_templates.cpp` | Pentagon, star and heart, by comparing whole outlines |
| `shape_polygons.cpp` | Triangles and four-sided shapes, by their corners |
| `shape_recognizer_parts.hpp` | What these files share. Only the recognizer includes it |

## Fewer points, same line

A pen sends far more points than a line needs. `Simplify` drops a point only if the line stays within
three limits: how far it moves, how much it turns, and how much the width changes. With the default
settings that removes most points.

Few points joined by straight pieces show corners in round parts. So `SmoothCurves` adds points on a
curve each time the stroke is drawn. They are not stored: the stroke stays small, and only drawing
does a little more work. Corners sharper than 60 degrees stay sharp.

## Settings

In `InkingConfig` (`src/core/ink_config.hpp`):

| Setting | What it changes |
|---|---|
| `dynamics.enableGaussianRadiusSmoothing`, `radiusSmoothingKernelSigmaMm` | Evening out the width |
| `postProcessing.enableSimplification`, `simplificationToleranceMm`, `simplificationMaxTurnDeg`, `simplificationRadiusTolerance` | Which points are dropped |
| `postProcessing.enableCurveSmoothing`, `curveSmoothingMaxTurnDeg` | How round curves are drawn |
| `postProcessing.keepRawPoints` | Also keeps the line as it was before |
| `shapeSnapping` | When a stroke snaps, and how neat a drawing must be for each shape |

If you turn curve smoothing off or change it, pass the same settings to `Folio::Draw`. Try them all in
the Post-process and Recognizer tabs of the inspector.
