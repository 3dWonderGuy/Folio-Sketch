// The surface being drawn on: how rough it is and how it takes up ink.
//
// Only the experimental raster brushes (ink_raster.hpp) and their renderers use this. Ordinary
// strokes ignore it.

#ifndef FOLIO_PIPELINES_RASTER_SURFACE_MATERIAL_HPP_
#define FOLIO_PIPELINES_RASTER_SURFACE_MATERIAL_HPP_

#include <cstdint>

namespace Folio {

// The shape of the surface grain. The renderers compute it from world coordinates.
enum class SurfaceTexturePattern : uint8_t {
  SmoothPaper = 0,       // Very fine grain: pens and markers
  ColdPressPaper = 1,    // Irregular dimples: watercolor, pencil, charcoal
  RoughPastelTooth = 2,  // Strong grain: pastel and chalk
  WovenCanvas = 3,       // Crossed threads: oil and acrylic
  ConcreteWall = 4       // Coarse pits: spray paint
};

// The properties of one surface. The static functions are the ready-made surfaces.
struct SurfaceMaterial {
  SurfaceTexturePattern pattern = SurfaceTexturePattern::SmoothPaper;
  float toothDepth = 0.0f;    // How deep the grain is: 0 = glass, 1 = very rough
  float toothScaleMm = 0.8f;  // Size of one grain, mm
  float absorbency = 0.2f;    // How much liquid soaks in: 0 = none, 1 = blotting paper
  float surfaceDrag = 0.1f;   // Friction felt by dry media, 0 to 1

  // Printer paper: no visible grain.
  [[nodiscard]] static constexpr SurfaceMaterial SmoothPaper() noexcept {
    return {.pattern = SurfaceTexturePattern::SmoothPaper,
            .toothDepth = 0.0f,
            .toothScaleMm = 0.5f,
            .absorbency = 0.15f,
            .surfaceDrag = 0.05f};
  }

  // A sketchbook page: a light grain that shows under a pencil.
  [[nodiscard]] static constexpr SurfaceMaterial SketchbookFine() noexcept {
    return {.pattern = SurfaceTexturePattern::ColdPressPaper,
            .toothDepth = 0.25f,
            .toothScaleMm = 0.6f,
            .absorbency = 0.3f,
            .surfaceDrag = 0.15f};
  }

  // Watercolor paper: dimpled, and soaks up a lot of liquid.
  [[nodiscard]] static constexpr SurfaceMaterial ColdPressWatercolor() noexcept {
    return {.pattern = SurfaceTexturePattern::ColdPressPaper,
            .toothDepth = 0.55f,
            .toothScaleMm = 1.2f,
            .absorbency = 0.8f,
            .surfaceDrag = 0.25f};
  }

  // Pastel paper: strong grain that catches chalk on its high spots.
  [[nodiscard]] static constexpr SurfaceMaterial RoughPastel() noexcept {
    return {.pattern = SurfaceTexturePattern::RoughPastelTooth,
            .toothDepth = 0.75f,
            .toothScaleMm = 0.9f,
            .absorbency = 0.4f,
            .surfaceDrag = 0.45f};
  }

  // Painter's canvas: woven threads, soaks up little.
  [[nodiscard]] static constexpr SurfaceMaterial OilCanvasWeave() noexcept {
    return {.pattern = SurfaceTexturePattern::WovenCanvas,
            .toothDepth = 0.65f,
            .toothScaleMm = 1.1f,
            .absorbency = 0.1f,
            .surfaceDrag = 0.35f};
  }

  // A wall: coarse pits, for spray paint.
  [[nodiscard]] static constexpr SurfaceMaterial ConcreteWall() noexcept {
    return {.pattern = SurfaceTexturePattern::ConcreteWall,
            .toothDepth = 0.85f,
            .toothScaleMm = 1.6f,
            .absorbency = 0.5f,
            .surfaceDrag = 0.6f};
  }
};

}  // namespace Folio

#endif  // FOLIO_PIPELINES_RASTER_SURFACE_MATERIAL_HPP_
