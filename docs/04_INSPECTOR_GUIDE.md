# How to use the inspector

The inspector is a small drawing app for trying Folio-Sketch. You write, look at what the library
made of your stroke, change a setting, and see the difference. How its code is laid out is in
[inspector/README.md](../inspector/README.md).

## Start it

From the main folder:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DFOLIO_SKETCH_BUILD_OLD_INSPECTOR=OFF
cmake --build build --parallel 4
./build/folio_inspector
```

On an Android tablet, with `ANDROID_HOME` set to the Android SDK:

```sh
inspectorV2.0/android/gradlew -p inspector/android installDebug
```

Then open **Folio Inspector 3**.

Use a Release build when you judge speed. A Debug build is much slower.

## The screen

| Where | What is there |
|---|---|
| Top | `<<` hides the settings (`>>` shows them), then the tabs. On the right: zoom (tap for 100%), Light or Dark, Hide data or Show data |
| Left | Erase, Undo, Redo, Clear, and below them the settings of the open tab |
| Bottom | Switches for the marks drawn on the page, then the values and graphs of the open tab |
| Middle | The page |

Drag an empty part of the settings panel to scroll it.

## Controls

| To | Pen or touch | Mouse and keyboard |
|---|---|---|
| Write | Pen | Left button |
| Move the page | Two fingers | Middle button, Shift + drag, or Shift + scroll |
| Zoom | Pinch with two fingers | Scroll |
| Undo, redo | Buttons | Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z |

A mouse has no pressure or tilt, so use a pen to tune those.

## Tune a setting

1. Open the tab for what you want to change.
2. Write something.
3. Move a slider. With **Try changes on last stroke** on, the stroke you wrote is drawn again with
   the new value, so you compare on the same input.
4. **Reset this tab** puts back the settings of this tab only. The others stay.

The Modeler, Width and Post-process tabs switch off the steps that come after them, so that later
steps do not disturb what you tune. The other tabs run everything, as an app does.

## The tabs

| Tab | Use it to | Worth knowing |
|---|---|---|
| Modeler | Tune smoothing and prediction | Shows the path only, not the ink. **Simulated Latency** and **Join lifts up to** exist only in the inspector |
| Width | Tune how pressure, speed and tilt change the width | Has presets for speed thinning |
| Post-process | Tune the clean-up when the pen lifts | **Points before** and **Points kept** show what was dropped |
| Recognizer | Tune hold-to-shape | Higher tolerance accepts sloppier drawings |
| Shapes | Draw shapes from a menu, and fill | **The pen** picks: draw a shape, paint bucket, or write |
| Brushes | Change pattern, nib, ends and paper grain | Some brushes move; **Play again** restarts them |
| Stroke Data | Read every sample of the last stroke | **Copy everything** puts it on the clipboard |
| Vector | See the outline used for export | **Copy SVG** puts it on the clipboard |
| Rendering | Tune the soft edge, very thin lines, and detail when zoomed out | Changes how all ink is drawn |
| Performance | Measure frame times and library speed | **Stress test** fills the page; Undo takes it away |

## Erase

Press **Erase** on the left, set **Size**, and choose with **Erase whole strokes** between removing
the whole stroke or only the part you touch. Press **Erase** again to write.

## Keep what you found

The settings you tune are fields of `Folio::InkingConfig`. Copy the values you like into your app:
see [Use it in your app](03_INTEGRATION_GUIDE.md).
