# Capsules (`src/pipelines/capsule`)

Turns a stroke into capsules: short lines with round ends, which the GPU draws directly. This is how
all ink reaches the screen, both while drawing and afterwards.

| File | What it does |
|---|---|
| `ink_capsule.hpp` | The capsule itself (`CapsuleInstance`, 32 bytes) and the `CapsuleBuilder` functions |
| `ink_capsule_builder.cpp` | Plain lines: solid, dashed and dotted |
| `brush_capsule_builder.cpp` | Strokes with a brush: coats, nibs, stamps and weaving |
