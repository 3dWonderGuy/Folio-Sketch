# Pipelines (`src/pipelines`)

A finished or live stroke is a list of points with a width. Each folder turns such a list into
something that can be drawn or exported.

| Folder | Gives | Used for |
|---|---|---|
| [`capsule/`](./capsule/) | Capsules: short lines with round ends | All ink on screen, live and stored |
| [`fill/`](./fill/) | Triangles, or lines and dots | Filled shapes, and the paint bucket |
| [`vector/`](./vector/) | An outline | SVG, PDF and the clipboard |
| [`raster/`](./raster/) | Dabs: small stamps of paint | Experimental painting brushes |

None of them keeps anything between calls. Apps normally reach capsules, outlines and dabs through
`InkEngine`; the fill functions are called directly.

## Fill

| File | What it does |
|---|---|
| `fill/ink_fill.hpp` | Fills an outline you already have: solid, gradient, hatched or dotted |
| `fill/region_fill.hpp` | The paint bucket: finds the closed area around a tapped point |
