# Projects to write myself

Small programs that rebuild one idea of Folio-Sketch each, from an empty folder. The goal is to
understand the library, not to replace it.

**Rules**
- Write all the code by hand. An AI may explain, but not write.
- Read the file in the library first, close it, then build from memory.
- It is done when I can explain to a friend why it works, and what breaks without it.

## Signals and pen feel

- [ ] **Shaky line filter.** Smooth a noisy mouse line with a spring and a damper, then plot it
      against the raw line. Python is fine. *Learn:* smooth against late.
      See `src/engine/physics/`
- [ ] **Predictor.** Guess with a Kalman filter where the mouse is 10 ms from now, and measure how
      wrong the guess is. *Learn:* state, noise, why corners overshoot.
      See `src/engine/physics/`
- [ ] **Pressure and speed to width.** One curve for pressure, one for speed, and a limit on how fast
      the width may change. *Learn:* response curves, noise in a derivative.
      See `src/engine/stylus_dynamics.hpp`
- [ ] **Latency meter.** Measure the time from a mouse event to the finished picture, and show it as
      a graph. *Learn:* timing, buffers, screen refresh.
      See `inspector/latency.hpp`

## Geometry

- [ ] **Fewer points.** Drop the points a line does not need, and show how many are left and how far
      the line moved. *Learn:* recursion, error against memory.
      See `src/engine/post_processing/`
- [ ] **Shape recognizer.** Tell a hand-drawn line, circle and rectangle apart. *Learn:* fitting,
      least squares, when to say "I don't know".
      See `src/engine/post_processing/shape_recognizer.cpp`
- [ ] **Eraser.** Find which strokes a moving circle touches, quickly, among 10,000. *Learn:*
      distance to a line, bounding boxes.
      See `src/core/stroke_collision.hpp`

## Graphics

- [ ] **One soft line.** A window with one line with round ends and soft edges that follows the
      mouse. *Learn:* shaders, distance to a capsule.
      See `folio_backends/common/gl_capsule_renderer.cpp`
- [ ] **10,000 lines.** Draw them one by one, then all in one call, and compare the time. *Learn:*
      buffers, instancing.
      See `folio_backends/common/gl_capsule_renderer.cpp`
- [ ] **Page in a picture.** Keep finished lines in a picture and draw only the new one. *Learn:*
      framebuffers, why a full page can be as fast as an empty one.
      See `inspector/screen.cpp`
- [ ] **Ray marcher.** A few 3D capsules with a light, in one shader on shadertoy.com. *Learn:*
      distance fields in 3D.

## All together

- [ ] **Mini PCB viewer.** Draw copper traces, which are capsules, and mark the ones that are too
      close to each other.
- [ ] **Tiny ink app.** Write, erase, undo and save, in under 1,000 lines, without the library.

Start with *Shaky line filter* and *One soft line*.
