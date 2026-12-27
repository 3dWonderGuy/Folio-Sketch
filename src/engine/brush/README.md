# Folio Brush Engine

A brush is data: a list of coats painted on top of each other, and rules that change them along the
way (thicker when pressed, lighter when fast). A new brush needs no new code in the library.

| File | What it does |
|---|---|
| `brush.hpp` | `Brush`, its coats, nibs and rules |
| `stamp_shape.hpp` | Small drawings a brush can stamp along the line |
| `brush_presets.hpp`, `.cpp` | The built-in brushes |
| `brush_modulator.hpp`, `.cpp` | Works out what the rules do at one point of a stroke |
| `brush_serialization.hpp`, `.cpp` | Saves a brush as text and reads it back |

---

## Core Concepts

A brush consists of three parts:

```text
┌────────────────────────────────────────────────────────────────────────┐
│                                 Brush                                  │
│  Global settings: opacity, paper grain depth, union overlap            │
│                                                                        │
│  ┌──────────────────────────────────────────────────────────────────┐  │
│  │                    Coat Layer 1 (e.g. Shadow)                    │  │
│  │  - Name & BlendMode    - Nib Shape (Round, Oval, Chisel, Square) │  │
│  │  - Offsets (X, Y)      - Signal Modulators                       │  │
│  └──────────────────────────────────────────────────────────────────┘  │
│  ┌──────────────────────────────────────────────────────────────────┐  │
│  │                    Coat Layer 2 (e.g. Core Ink)                  │  │
│  │  - Name & BlendMode    - Nib Shape                               │  │
│  │  - Width Scale         - Signal Modulators                       │  │
│  └──────────────────────────────────────────────────────────────────┘  │
└────────────────────────────────────────────────────────────────────────┘
```

1. **`Brush`**: The container for the brush. Holds one or more coat layers.
2. **`BrushCoatSpec`**: A single layer in the stroke. Has its own **`BrushNib`** (tip shape), paint method, blend mode, and modulators.
3. **`BrushModulator`**: Routes an input **Source** (pressure, tilt, speed) through a **Waveform** curve to a visual **Target** (width, opacity, color, offset).

---

## How to Create Brushes

A `Brush` is everything about how a stroke looks: width, color, line pattern, which pen inputs
change the width, and the coats that paint it. `Brush{}` is a plain solid pen. Change what you
like, then pass it to `InkEngine::BeginStroke`:

```cpp
Folio::Brush pen;
pen.widthMm = 0.8f;
pen.color = Folio::ColorRgba::FromArgb(0xFF0073FF);
engine.BeginStroke(sample, pen);
```

### 1. Basic Single-Coat Pen (Ballpoint / Ink)
```cpp
#include "engine/brush/brush.hpp"

Folio::Brush pen;
pen.name = "Ballpoint Pen";

pen.AddCoat("Ink", 0.40f)
   .BindRange(Folio::ModulatorSource::Pressure, Folio::ModulatorTarget::RadiusScale, 0.5f, 1.2f);
```

### 2. Highlighter (Chisel Nib + No Darkening Overlaps)
```cpp
Folio::Brush highlighter;
highlighter.name = "Highlighter";
highlighter.opacity = 0.38f;
highlighter.unionOverlap = true; // Overlapping lines will not darken

auto& coat = highlighter.AddCoat("Felt", 1.90f);
coat.SetNib(Folio::NibShape::Chisel, /*aspectRatio=*/3.0f, /*angleRad=*/-0.785f);
coat.blendMode = Folio::CoatBlendMode::MaxUnion;
```

### 3. Multi-Coat Brush (Calligraphy with 3D Drop Shadow)
Each layer can use a completely different nib shape and offset:
```cpp
Folio::Brush brush;
brush.name = "3D Calligraphy";

// Layer 1: Darkened offset shadow underneath
auto& shadow = brush.AddUnderlayCoat("Shadow", /*widthScale=*/1.1f, 
                                     /*offsetX=*/0.4f, /*offsetY=*/0.6f, 
                                     /*opacity=*/0.5f, /*lightness=*/-0.3f);
shadow.colorMode = Folio::CoatColorMode::InheritBase;

// Layer 2: Main stroke on top using a Chisel nib
auto& core = brush.AddCoat("Core", 1.0f);
core.SetNib(Folio::NibShape::Chisel, /*aspectRatio=*/3.5f, /*angleRad=*/-0.785f);
```

### 4. Shading Pencil (Tilt Widening + Paper Tooth Specks)
```cpp
Folio::Brush pencil;
pencil.name = "Shading Pencil";
pencil.useTilt = true;
pencil.grain = 0.85f;
pencil.grainScale = 2.4f;

// Layer 1: Graphite core (tilt widens, pressure darkens)
pencil.AddCoat("Body", 0.55f)
      .SetNib(Folio::NibShape::Oval, /*aspectRatio=*/1.8f)
      .BindRange(Folio::ModulatorSource::Pressure, Folio::ModulatorTarget::OpacityScale, 0.12f, 1.0f)
      .BindRange(Folio::ModulatorSource::Tilt, Folio::ModulatorTarget::RadiusScale, 1.0f, 2.5f);

// Layer 2: Loose surface specks scattered on paper
pencil.AddStampCoat("Specks", /*widthScale=*/0.10f, /*gapRatio=*/0.22f, /*lengthRatio=*/0.0f)
      .Bind(Folio::ModulatorSource::StampIndex, Folio::ModulatorTarget::LateralOffset,
            Folio::ModulatorWaveform::HashRandom, -0.5f, 0.9f);
```

### 5. Your Own Stamp Shape
A stamp can be any small drawing, measured in line widths. Give several and they are stamped in
turn. Flag Banner and Music Staff are made this way.
```cpp
Folio::StampShape cross;
cross.paths.push_back({{{-0.5f, 0.0f, 0.05f}, {0.5f, 0.0f, 0.05f}}}); // x, y, half thickness
cross.paths.push_back({{{0.0f, -0.5f, 0.05f}, {0.0f, 0.5f, 0.05f}}});

Folio::Brush crosses;
crosses.AddStampCoat("Crosses", /*widthScale=*/1.0f, /*gapRatio=*/1.5f, /*lengthRatio=*/0.0f)
       .stamps = {cross};
```

Two stamp coats can also cross over and under each other: set `weaveWithNext` on the first, and use
`ModulatorTarget::Depth` to say which one is on top where. Twisted Yarn is made this way.

---

## Quick API Reference

### Nib
`.SetNib(shape, aspectRatio, angleRad, followPath, roundness)`, with a shape of `Round` (the
default), `Oval`, `Square` or `Chisel`.

### Rules
- `.BindRange(source, target, from, to, fullAt = 1)`: the simple one. The target goes from `from`,
  when the source is 0, to `to`, when it reaches `fullAt`. Thicker when pressing harder:
  `BindRange(Pressure, RadiusScale, 0.5f, 1.2f)`.
- `.BindNoiseToWidth(min, max, frequency)`: an uneven, hand-made edge.
- `.BindPeriodic(...)`: a wave whose length is in line widths.
- `.Bind(...)`: anything else.

### Full Signal Matrix (`.Bind(...)`)
Connects any **source** -> **waveform** -> **target**. What each one means is in `brush.hpp`.
- **Sources**: `Pressure`, `Tilt`, `Velocity`, `TravelAngle`, `ArcLength`,
  `StrokeProgress`, `DistanceRemaining`, `StampIndex`, `InkFlow`, `TimeSeconds`, `TimeSinceInput`,
  `TimeSinceStrokeEnd`.
- **Waveforms**: `Linear`, `SineWave`, `TriangleZigzag`, `MirrorCycle`, `AlternateSwap`, `ValueNoise1D`, `HashRandom`,
  `EaseOutClamped`, `BlinkPulseClamped`, `TravelingWaveJelly`,
  `SpringSettle`.
- **Targets**: `RadiusScale`, `OpacityScale`, `LateralOffset`, `WorldOffsetX/Y`, `HueShiftDeg`, `LightnessShift`,
  `StampLength`, `Depth`.
