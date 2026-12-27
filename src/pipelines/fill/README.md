# Fills (`src/pipelines/fill`)

Colors the inside of shapes. Apps use it through `Folio::Fill` and `Folio::FindArea`.

| File | What it does |
|---|---|
| `ink_fill` | Fills an outline you already have: color, gradient, hatch lines or dots |
| `region_fill` | The paint bucket: finds the closed area around a tapped point |

- Solid colors and gradients become triangles (`FillGeometry::mesh`), cut by libtess2.
- Hatch lines and dots become capsules (`FillGeometry::lines`), drawn like ink.
- Draw a fill below the outline of its shape.
- `softEdgeMm` fades the edge, for fills without an outline to cover it.
