# Vector outlines (`src/pipelines/vector`)

Turns a stroke into the outline of its ink, for export (SVG, PDF) and the clipboard. Fill the outline
with the non-zero rule. On screen, ink is drawn with capsules instead.

| File | What it does |
|---|---|
| `ink_path.hpp` | `InkPath`: an outline as move, line, curve and close steps. `toSvgPath()` writes it as SVG |
| `ink_generator.hpp` | `InkGenerator`: from a stroke to an `InkPath`. Start here |
| `ink_generator_stroke.cpp` | The way in: picks one of the files below |
| `ink_generator_ribbon.cpp` | A solid line: walks along both edges and joins them |
| `ink_generator_caps.cpp` | The ends of a line, and single dots |
| `ink_generator_polygon.cpp` | A closed shape: an outer and an inner loop |
| `ink_generator_patterns.cpp` | Dashed, dotted and dash-dot lines |
| `ink_ribbon_corner.hpp`, `.cpp` | One corner of the edge, on its inside and outside |
| `ink_stroke_filter.hpp`, `.cpp` | Removes points that would give the edge a kink |
| `ink_geometry_utils.hpp`, `.cpp` | Directions, crossings and removing small loops |

The nib (`CapType`) is `Round`, `Chisel` or `Square`.
