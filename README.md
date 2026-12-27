# Folio-Sketch
*A 2D inking engine: turns pen movement into natural looking ink, on any platform*

[![License: AGPL v3](https://img.shields.io/badge/License-AGPL_v3-blue.svg)](LICENSE)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)]()

You give it pen samples, it gives you ink: smooth, with a width that follows pressure, speed and
tilt. It works in millimeters on the page and does not depend on any graphics library or operating
system.

```cpp
#include "folio_sketch.hpp"

Folio::Pen pen;
Folio::Brush brush = Folio::GetBrush(Folio::BrushPreset::FountainPen);

pen.Down(sample, brush);                 // The pen touches the page
pen.Move(sample);                        // Every time it moves
const Folio::Ink& live = pen.Frame(now); // Every screen refresh: what to draw
Folio::Stroke stroke = pen.Up();         // It lifts. Keep the stroke.
```

**From the Author:** I worked really hard to make this libray have best support for multiplatform applications it should provide equal experiance on any operating system (Android, IOS, Windows, Linux). I also tried to make its use as intuitive as possilbe so it should not take too long to connect it to your application. 
I could not find a good multiplatfrom inking engine and usualy I had to rely on some type of framework, I wanted something very fast and efficient and able to acess raw hardware power of device and push inking latency to sub 5ms directly competing and even beating some consumer availble applications in quality and feel. I decided to bring something new to community and took on challange to creat high perfofrmance inking engine from scratch with good help of modern available tools. I hope this would be good addition to opensource community. Also I want to say thank to developers behind Rnote, ++Xjounral and google developers who opensourced the Cahier app and underlying libraries. Thank you for taking interest in my library I hope you find it useful

---

## What it does

- **Pen feel**: smooths the path, guesses a little ahead of the pen to hide the delay of the screen,
  and tidies the stroke when the pen lifts. Everything can be tuned.
- **Brushes**: plain pen, fountain pen, highlighter, pencils that shade when tilted, and playful ones
  that drip, blink or snow. You can build your own and save them as text.
- **Shapes**: hold the pen still and the stroke becomes a clean line, circle, polygon, star or heart.
- **Fill**: colors, gradients, hatching and dots, and a paint bucket.
- **Eraser**: whole strokes or only the part it touches.
- **Export**: strokes as outlines for SVG and PDF.

Saving pages, undo, layers and palm rejection belong to your app:
[what belongs where](docs/BOUNDARY.md).

## The three parts

| Folder | What it is | Do you need it? |
|---|---|---|
| `src/` | The library. Works out what to draw | Yes |
| `folio_backends/` | Ready-made renderers: OpenGL, SDL GPU (Vulkan, Direct3D 12, Metal) and zero latency for Android | Only if you do not draw the ink yourself |
| `inspector/` | An app to try every setting, look at the numbers and measure speed | No, it can be deleted |

`inspectorV2.0/` is the old inspector and will be removed.

## Try it

You need CMake, a C++20 compiler and, the first time, a network connection.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DFOLIO_SKETCH_BUILD_OLD_INSPECTOR=OFF
cmake --build build --parallel 4
./build/folio_inspector      # Every setting and graph
./build/folio_tiny_app       # The smallest app that writes: examples/tiny_app.cpp
ctest --test-dir build       # The tests
```

| Platform | State |
|---|---|
| Linux, Android | Used and tested |
| Windows, Mac | Builds and passes its tests online, not tried by hand yet |
| iPad | The library compiles, not tried yet |

## Documentation

- [Use it in your app](docs/03_INTEGRATION_GUIDE.md): start here
- [How the ink is made](docs/01_CORE_ARCHITECTURE.md)
- [How the ink gets on the screen](docs/02_BACKENDS_AND_SCANOUT.md), with zero latency on Android
- [What belongs in the library and what in the app](docs/BOUNDARY.md)
- [How to use the inspector](docs/04_INSPECTOR_GUIDE.md), and [how its code is laid out](inspector/README.md)
- Each folder in `src/` has a README that says what every file does:
  [core](src/core/README.md), [engine](src/engine/README.md),
  [brushes](src/engine/brush/README.md), [clean-up and shapes](src/engine/post_processing/README.md),
  [pipelines](src/pipelines/README.md)

---

## License
Copyright (C) 2026 [3dWonderGuy](https://github.com/3dWonderGuy).

Folio-Sketch is licensed under the [GNU Affero General Public License v3.0 (AGPLv3)](LICENSE), with one additional attribution term: apps that include it must credit it on their About or Credits screen. The exact wording is in [NOTICE](NOTICE).

For closed-source use, a commercial license is available: [open an issue](https://github.com/3dWonderGuy/Folio-Sketch/issues) to ask.

Brush designs: many presets were inspired by and rebuilt from Google's [Cahier](https://github.com/android/cahier) sample app (Apache 2.0).

To contribute, see [CONTRIBUTING.md](CONTRIBUTING.md).
