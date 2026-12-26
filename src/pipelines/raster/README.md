# Raster dabs (`src/pipelines/raster`)

Experimental. Paints a stroke as many small stamps ("dabs") close together, the way painting apps
do, for media with texture: charcoal, pastel, oil, watercolor. Ordinary pens do not use it.

| File | What it does |
|---|---|
| `ink_raster.hpp` | One dab (`RasterDabInstance`, 32 bytes), the brush settings, and `RasterDabBuilder` |
| `surface_material.hpp` | Paper and canvas: how rough it is and how it takes up ink |
| `ink_raster_builder.cpp` | Walks along the stroke and puts down the dabs; the built-in media |

- `BuildDabInstances` makes the dabs of a whole stroke.
- `AppendDabInstances` adds only the new ones while drawing. A `RasterWalkCursor` remembers where the
  last call stopped.
- `GetProBrushPreset` gives the settings of a built-in medium.

How the paper feels comes from `SurfaceMaterial` (`surface_material.hpp`). A renderer for the
dabs is in `folio_backends/`.
