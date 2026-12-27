# How the ink gets on the screen

`folio_backends/` draws the ink that the library makes. It is optional: any renderer that can draw
capsules works. It does not depend on the inspector.

| Folder | What it does |
|---|---|
| `common/gl_capsule_renderer`, `gl_fill_renderer` | Ink and fills with OpenGL 3.3 or OpenGL ES 3 |
| `sdl_gpu/sdl_gpu_ink_renderer` | The same with SDL GPU: Vulkan, Direct3D 12 or Metal |
| `sdl_gpu/sdl_gpu_presenter` | The same, and it also takes care of the window |
| `common/front_layer.hpp`, `android/front_layer.cpp` | Zero latency on Android 13 and later |
| `common/log.hpp` | Messages. `SetLogFunction` sends them to your app |
| `common/gl_raster_dab_renderer` | Dabs of the experimental painting brushes |
| `desktop/`, `android/android_frontbuffer`, `android/folio_android_jni.cpp` | Older ways to show ink with OpenGL. The new inspector does not use them |
| `ios/` | A place for iPad code, without drawing yet |

## Which one to use

| Platform | Use |
|---|---|
| Linux, Windows, Mac | SDL GPU |
| Android | OpenGL ES with `FrontLayer`, because zero latency needs it |
| An app that already uses OpenGL | `GlCapsuleRenderer` and `GlFillRenderer` |

Direct3D and Metal shaders are included and compile, but only Vulkan was tried on a real computer.

## How a capsule is drawn

For each capsule the graphics chip draws one rectangle, a little larger than the capsule. A shader then
measures for each pixel how far it is from the line in the middle:

- nearer than the radius: ink
- at the edge: fades over two pixels, so it looks smooth
- farther: nothing

Lines thinner than a few pixels get paler instead of thinner, or they would look broken when zoomed
out. `SetEdgeStyle` changes both.

Some ink is first drawn on an empty layer, and the layer is then put on the page. That way a see-through
stroke does not get darker where it crosses itself. A pencil does get darker there, on purpose. Which
ink needs a layer is decided in `common/coat_plan.hpp`, for all renderers alike.

## Zero latency on Android

Normally ink waits in a queue: the app draws a frame, hands it over, and the screen shows it one or two
refreshes later. That wait is most of the delay you feel.

`FrontLayer` puts a second picture over the window, and the screen reads it all the time. New ink in it
is seen the next time the screen passes that spot.

1. **Pen moves:** the changed part is drawn in a hidden copy, then copied over at once, so nothing half
   done is ever seen.
2. **Pen lifts:** the app draws the finished stroke on the page as usual.
3. **That frame is shown:** at the same moment the system takes the stroke off the front layer. So
   nothing blinks.

In the inspector on a Galaxy tablet this gives about 12 ms from the pen to the screen. It
needs Android 13. It cannot show brushes that darken or brighten what is below them; `CanShow` tells
you, and those strokes go through normal frames.

`common/front_layer.hpp` shows the calls in order. `inspector/live_ink` is a working example.

## Two things to know

- **Do not draw the whole page for every pen sample.** Keep the finished strokes in a picture and draw
  only the live stroke on top. `inspector/screen` does this.
- **Hand SDL GPU many strokes in one call.** `Render` takes a list. One call for each stroke needs new
  memory every time.

After changing a shader in `sdl_gpu/shaders/`, run `generate.py` there. It needs `glslc` and
`shadercross` from SDL_shadercross.
