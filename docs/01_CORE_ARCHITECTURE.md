# How the ink is made

The library in `src/` is plain C++20. It knows nothing about windows, graphics or files.

```
pen sample -> 1. pressure -> 2. path -> 3. width -> 4. prediction -> capsules for the screen
                                                                          
                             pen up  -> 5. clean-up  -> stored stroke -> capsules, or outlines
```

All settings are in one struct, `InkingConfig` (`src/core/ink_config.hpp`), which explains each of
them. The names below are its parts. Everything is in millimeters on the page and in seconds, so ink
feels the same on every screen.

## 1. Pressure (`calibration`)

Pens report pressure differently. Very light pressure counts as none, very strong as full, and a curve
in between makes the pen feel softer or firmer:

$$p = \left(\frac{p_{raw} - p_{min}}{p_{max} - p_{min}}\right)^{gamma}$$

## 2. Path (`physics`, `filters`)

A pen on glass shakes a little. The ink behaves like a small weight that the pen pulls along on a
spring, with a brake so that it does not swing past corners. The weight cannot follow the shaking, so
the line comes out smooth:

$$\frac{d^2x}{dt^2} = \frac{x_{pen} - x}{springMassConstant} - dragConstant \cdot \frac{dx}{dt}$$

- A tighter spring stays closer to the pen, a softer one is smoother but trails behind.
- Sharp turns get extra points, so corners are not cut off.
- When the pen rests, the simulation rests too. Otherwise corners would get little hooks.
- At pen up the ink moves on until it reaches the pen.

This part is Google's
[ink stroke modeler](https://github.com/google/ink-stroke-modeler), in `third_party/`.
`src/engine/physics/` connects it. Its wobble filter and loop mitigation can be turned on in `filters`.

## 3. Width (`dynamics`)

Pressure makes the line wider, speed makes it thinner, and tilt can make it wider. The change is spread
over a distance: getting thinner goes fast, getting wider again slowly, so there are no blobs after
corners. Speed is judged as the hand moved it on the screen, whatever the zoom.

The code is in `src/engine/stylus_dynamics.hpp`.

## 4. Prediction (`prediction`)

A screen always shows the past. To hide that, a short tail is drawn ahead of the pen, where it will
probably be in a few milliseconds. A Kalman filter makes the guess. The tail gets thinner and fades
out, and it is left out in sharp turns, where a guess would stick out. The next real sample replaces
it, and it never becomes part of the stroke.

## 5. Clean-up (`postProcessing`)

When the pen lifts, bumps in the width are evened out and unneeded points are dropped. Each time the
stroke is drawn, a smooth curve goes through the points that are left. See
[`post_processing/`](../src/engine/post_processing/README.md), which also has the shape recognizer.

## What comes out

| What | For | From |
|---|---|---|
| Capsules: short lines with round ends, 32 bytes each | The screen | `Pen::Frame`, `Folio::Draw` |
| Outlines | SVG, PDF, printing | `Folio::DrawVector` |
| Triangles and capsules | The inside of shapes | `Folio::Fill` |

Why capsules? A graphics chip draws one with a simple question for each pixel: how far am I from the
line in the middle? So there are no triangles to make first, and the edge is smooth at any zoom. A
stroke is a chain of them. See [pipelines](../src/pipelines/README.md).
