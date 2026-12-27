# Inspector

For testing Folio-Sketch: write, see what the library made of it, and try settings on what you
wrote. It makes all its ink through `folio_sketch.hpp`, so it is
also an example of how to use the library.

```
pen / finger / mouse -> Input -> Tool -> Page -> Screen -> Painter -> display
                                  ^
                                Panel (tabs)
```

| File | Its one job |
|---|---|
| `main.cpp` | Opens the window and runs the loop |
| `app` | Holds the parts below and connects them |
| `input` | Decides who is touching: the pen and mouse use the tool, two fingers move and zoom |
| `input_settings.hpp` | What can be tuned about the pen before the library gets its samples |
| `view.hpp` | Turns pixels into millimeters on the page, and back |
| `tools/` | What the pen can do on the page: write, erase, draw shapes and fill |
| `tabs/` | One file for each thing to inspect: its settings, values, graphs and marks |
| `page` | The strokes, and undo and redo |
| `screen` | Decides what of the page is drawn again, and when |
| `painter.hpp` | Draws it, with `folio_backends`: `painter_sdl_gpu.cpp` on computers, `painter_opengl.cpp` on Android |
| `live_ink` | Zero latency: puts the stroke being written straight on the screen. Only on Android |
| `panel` | The tabs on top, and the places for what the chosen tab shows |
| `live_data` | The values and graphs that tabs pick from |
| `playback` | Brushes that move by themselves, and the snow |
| `latency.hpp` | Measures the time from the pen to the screen. The wait for the screen itself is known only on Android |
| `recording.hpp` | The last stroke, as sent by the pen and as made by the library |

Each tab runs only its own step and those before it, so that later steps cannot disturb what you
tune: Modeler (path), Width (+ width), Post-process (+ clean-up at pen up). The other tabs run
everything, as an app does. Settings are kept when you change tabs, and each tab resets only its own.

On a tablet it is the app "Folio Inspector 3", which can be installed next to the old one. `android/`
has what only Android needs. From the main folder, with `ANDROID_HOME` set to the Android SDK:

```
inspectorV2.0/android/gradlew -p inspector/android installDebug
```

To add a tab: see `tabs/tab.hpp`. `tabs/width_tab.cpp` is a short example.

Keys: Ctrl+Z undo, Ctrl+Shift+Z or Ctrl+Y redo. Scrolling zooms. Dragging with the
middle mouse button moves the page; on a touchpad, hold Shift and scroll or drag.
