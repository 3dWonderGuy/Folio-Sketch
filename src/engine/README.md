# Engine (`src/engine`)

Turns pen samples into ink. Apps use it through `Folio::Pen` in `src/folio_sketch.hpp`. Behind that
is `InkEngine`, and everything else here is a part it uses.

```
pen sample -> smoothing (physics/) -> width (stylus_dynamics.hpp) -> the line so far
                                                                        |
              pen up: clean-up (post_processing/) -> finished stroke <--+--> what to draw now
```

## Files

| File | What it does |
|---|---|
| `ink_engine.hpp` | Start here. The whole engine, with the order to call things in |
| `ink_engine.cpp` | Settings, pen down, pen moves, pen up |
| `ink_engine_modeling.cpp` | From a pen sample to a point of ink with a width |
| `ink_engine_drawing.cpp` | What to draw while the pen is down, and the predicted tail |
| `ink_engine_snapping.cpp` | Turning a held stroke into a shape, and reshaping it |
| `ink_engine_brushes.cpp` | Drawing, measuring and outlining stored strokes |
| `stylus_dynamics.hpp` | How pressure, tilt and speed change the width |

## Folders

| Folder | What it does |
|---|---|
| `physics/` | Talks to Google's ink stroke modeler, and finishes the end of a stroke |
| [`post_processing/`](post_processing/) | Clean-up after pen up, and shape recognition |
| `shapes/` | Turns a `ShapeDefinition` into points |
| [`brush/`](brush/) | What a brush is, the built-in ones, saving and loading |
| `effects/` | Falling snow for the Snow Cloud brush. Separate from the engine; the host runs it |

## Using InkEngine directly

`Folio::Pen` does this for you. Without it:

- Call `UpdateHoldToSnap` and `DropStalePrediction` every frame while the pen is down.
- Ask for `LiveCapsuleSpan` and `PredictedCapsuleSpan` once a frame, and draw both.
- Store what `FinishStroke` returns: the brush, the points, and the shape if it is one. Everything
  else (capsules, outlines, eraser pieces) is built from those when needed.

An engine draws one stroke at a time. For two pens at once, use two engines.
