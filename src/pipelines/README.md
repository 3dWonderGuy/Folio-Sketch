# Pipelines (`src/pipelines`)

A finished or live stroke is a list of points with a width. Each folder turns such a list into
something that can be drawn or exported.

```
stroke -> capsule/ -> screen
       -> vector/  -> SVG, PDF
shape  -> fill/    -> screen, below the outline
```

| Folder | Gives | Used for |
|---|---|---|
| [`capsule/`](./capsule/) | Capsules: short lines with round ends | All ink on screen, live and stored |
| [`fill/`](./fill/) | Triangles, or lines and dots | Filled shapes, and the paint bucket |
| [`vector/`](./vector/) | An outline | SVG, PDF and the clipboard |
| [`raster/`](./raster/) | Dabs: small stamps of paint | Experimental painting brushes |

None of them keeps anything between calls. Apps reach them through
`src/folio_sketch.hpp`: `Pen::Frame` and `Draw` give capsules, `DrawVector` outlines, `Fill` and
`FindArea` fills. Dabs are not part of it yet.
