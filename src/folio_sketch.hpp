#pragma once
// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 3dWonderGuy (https://github.com/3dWonderGuy)
// Additional attribution term and commercial licensing: see NOTICE.

// 1. Core Foundations & Data Types
#include "core/ink_stroke_data.hpp"
#include "core/stroke_presets.hpp"
#include "core/ink_config.hpp"
#include "core/stroke_collision.hpp"

// 2. Output Pipelines (Capsule, Vector, Raster)
#include "pipelines/capsule/ink_capsule.hpp"
#include "pipelines/vector/ink_path.hpp"
#include "pipelines/vector/ink_generator.hpp"
#include "pipelines/raster/ink_raster.hpp"

// 3. Central Orchestrator, Dynamics, Post-Processing & Brushes
#include "engine/ink_engine.hpp"
#include "engine/stylus_dynamics.hpp"
#include "engine/post_processing/stroke_post_processor.hpp"
#include "engine/post_processing/shape_recognizer.hpp"
#include "engine/brush/brush_composer.hpp"
#include "engine/brush/brush_serialization.hpp"
#include "core/shape_geometry.hpp"
#include "core/shape_types.hpp"
#include "core/canvas_material.hpp"
#include "pipelines/fill/ink_fill.hpp"
#include "pipelines/fill/region_fill.hpp"
#include "engine/effects/snow_simulation.hpp"
