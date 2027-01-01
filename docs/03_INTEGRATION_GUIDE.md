# Use it in your app

Include one file: `src/folio_sketch.hpp`. Its comments explain every function. Two examples:

- [`examples/clean_host_integration.cpp`](../examples/clean_host_integration.cpp): only the calls,
  for an app that uses OpenGL
- [`examples/tiny_app.cpp`](../examples/tiny_app.cpp): a complete small app with a window

## 1. Add it with CMake

```cmake
add_subdirectory(third_party/Folio-Sketch)
target_link_libraries(my_app PRIVATE folio_sketch)
target_link_libraries(my_app PRIVATE folio_backends)  # Only if you use its renderers
```

The inspectors are not built then. `folio_backends` needs SDL3: add it before this.

## 2. Turn pen events into samples

```cpp
Folio::StylusInputPoint sample;
sample.x = (xPx - panX) / pixelsPerMm;  // Millimeters on the page
sample.y = (yPx - panY) / pixelsPerMm;
sample.pressure = pressure;             // 0 to 1. For a mouse, 0.5
sample.tiltX = tiltX;                   // Radians
sample.tiltY = tiltY;
sample.timestampSec = eventTimeSec;     // When the pen was there, not when you read the event
```

Pass every sample the system has, not only the latest one. The time matters: the smoothing depends on
it.

## 3. Write

```cpp
pen.Down(sample, brush, zoom);
pen.Move(sample);
strokes.push_back(pen.Up());
pen.Cancel();                    // For example when a palm touches the screen
```

`Folio::Stroke` is all you have to store. Everything else is made from it.

## 4. Draw

Finished strokes, once, into a picture you keep:

```cpp
Folio::Ink ink = Folio::Draw(stroke);
```

The live stroke, on top of that picture, on every screen refresh while the pen is down:

```cpp
const Folio::Ink& live = pen.Frame(nowSec);  // The same clock as the samples
```

When the pen lifts, draw the finished stroke in the same frame in which the live one disappears, or the
ink blinks. How to put capsules on the screen: [backends](02_BACKENDS_AND_SCANOUT.md).

## 5. The rest

| To | Use |
|---|---|
| Change how the pen feels | `pen.GetSettings()`, edit the copy, `pen.SetSettings(copy)` |
| Pick a brush, save it | `GetBrush`, `GetAllBrushes`, `SaveBrush`, `LoadBrush` |
| Erase | `Touches` for whole strokes, `Erase` for a part |
| Draw a shape from a menu | `MakeStroke(shape, brush)` |
| Draw your own curve, like a sine wave | `MakeStroke(points, brush)` |
| Import an SVG path | `InkPath::fromSvgPath`, then `MakeStrokes` for lines or `MakeShapes` for filled areas |
| Line shapes up with your grid | `pen.SetShapeAdjuster` |
| Fill | `Fill`, and `FindArea` for a paint bucket |
| Export | `DrawVector`, then `InkPath::toSvgPath` for SVG |
| Draw full pages fast when zoomed out | `Draw` with a `DrawDetail` |
| Select | `GetBounds`, `Touches` |
| Play moving brushes | `IsMoving`, and `Draw` with the time |

## Good to know

- One `Pen` draws one stroke at a time, on one thread. For two pens at once, use two.
- `SetSettings` cancels a stroke in progress, so call it between strokes.
- If you change curve smoothing or tilt settings, pass the same settings to `Draw` and `DrawVector`.
