#pragma once
// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 3dWonderGuy (https://github.com/3dWonderGuy)
// Additional attribution term and commercial licensing: see NOTICE.

// The one header an application needs: it includes the whole library. Start with InkEngine
// (engine/ink_engine.hpp), which takes pen samples and gives back ink.

// The basics: points, colors, settings, erasing
#include "core/ink_stroke_data.hpp"
#include "core/ink_config.hpp"
#include "core/stroke_collision.hpp"

// Ways to draw a stroke: capsules for the screen, outlines for export, dabs for painting
#include "pipelines/capsule/ink_capsule.hpp"
#include "pipelines/vector/ink_path.hpp"
#include "pipelines/vector/ink_generator.hpp"
#include "pipelines/raster/ink_raster.hpp"

// The engine, brushes, shapes, fills and effects
#include "engine/ink_engine.hpp"
#include "engine/stylus_dynamics.hpp"
#include "engine/post_processing/stroke_post_processor.hpp"
#include "engine/post_processing/shape_recognizer.hpp"
#include "engine/brush/brush_presets.hpp"
#include "engine/brush/brush_serialization.hpp"
#include "core/shape_geometry.hpp"
#include "core/shape_types.hpp"
#include "pipelines/raster/surface_material.hpp"
#include "pipelines/fill/ink_fill.hpp"
#include "pipelines/fill/region_fill.hpp"
#include "engine/effects/snow_simulation.hpp"
