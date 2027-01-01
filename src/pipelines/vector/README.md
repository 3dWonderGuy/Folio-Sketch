# Vector outlines (`src/pipelines/vector`)

Turns a stroke into the outline of its ink, for export (SVG, PDF) and the clipboard. Fill the outline
with the non-zero rule. On screen, ink is drawn with capsules instead.

| File | What it does |
|---|---|
| `ink_path.hpp` | `InkPath`: an outline as move, line, curve and close steps. `toSvgPath()` writes it as SVG, `fromSvgPath()` reads it |
| `ink_generator.hpp` | `InkGenerator`: from a stroke to an `InkPath`. Start here |
| `ink_generator_stroke.cpp` | The way in: a ring or an open stroke, solid or broken |
| `ink_generator_ribbon.cpp` | A solid line: both edges, the bends, and joining them |
| `ink_pen_tip.hpp`, `.cpp` | The shape of the pen tip, which shows at bends and at both ends |
| `ink_generator_patterns.cpp` | Dashed, dotted and dash-dot lines |
| `svg_path_reader.cpp` | `InkPath::fromSvgPath`: reads the text of an SVG path |
| `path_lines.hpp`, `.cpp` | The other way round: from an `InkPath` to the points of strokes and shapes |

The outline goes over itself where the stroke does. That is on purpose: every part only adds ink, so
with the non-zero rule nothing can go missing. The even-odd rule would leave holes.

`toleranceMm` sets how closely the outline follows the ink. A larger value gives a smaller file.

The nib (`CapType`) is `Round`, `Chisel` or `Square`.
