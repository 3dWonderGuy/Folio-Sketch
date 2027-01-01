cmake_minimum_required(VERSION 3.20)
project(FolioSketch VERSION 1.0.0 LANGUAGES CXX C)

# C++20 Standard Requirement
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

if(MSVC)
    set(CMAKE_OBJECT_PATH_MAX 1024)
    # Statically link MSVC C/C++ runtime (/MT in Release, /MTd in Debug)
    # This prevents 'VCRUNTIME140.dll / MSVCP140.dll missing' errors on target machines
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>" CACHE STRING "" FORCE)
    # Ensure Abseil matches the static runtime (/MT, /MTd)
    set(ABSL_MSVC_STATIC_RUNTIME ON CACHE BOOL "" FORCE)
    add_compile_options(/FS /bigobj /utf-8 /MP)
    add_compile_definitions(
        NOMINMAX
        _USE_MATH_DEFINES
        _CRT_SECURE_NO_WARNINGS
        _SILENCE_ALL_CXX17_DEPRECATION_WARNINGS
    )
elseif(WIN32 AND MINGW)
    # Statically link libgcc, libstdc++, and winpthread to prevent
    # 'libgcc_s_seh-1.dll / libstdc++-6.dll / libwinpthread-1.dll not found' errors
    add_link_options(-static -static-libgcc -static-libstdc++)
endif()

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    set(FOLIO_SKETCH_STANDALONE ON)
else()
    set(FOLIO_SKETCH_STANDALONE OFF)
endif()

option(FOLIO_SKETCH_BUILD_INSPECTOR "Build interactive Inking Diagnostic Playground and Inspector" ${FOLIO_SKETCH_STANDALONE})

# ==============================================================================
# InkStrokeModeler Dependency Resolution
# ==============================================================================
set(INK_STROKE_MODELER_DIR "")
if(NOT TARGET InkStrokeModeler::stroke_modeler)
    find_package(InkStrokeModeler QUIET)
    if(NOT InkStrokeModeler_FOUND)
        # 1. Check local third_party/ink-stroke-modeler
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ink-stroke-modeler/CMakeLists.txt")
            set(INK_STROKE_MODELER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ink-stroke-modeler")
            set(INK_STROKE_MODELER_BUILD_TESTING OFF CACHE BOOL "" FORCE)
            set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
            set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
            set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
            if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/abseil-cpp")
                set(FETCHCONTENT_SOURCE_DIR_ABSEIL-CPP "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/abseil-cpp" CACHE PATH "" FORCE)
                set(FETCHCONTENT_SOURCE_DIR_ABSEIL_CPP "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/abseil-cpp" CACHE PATH "" FORCE)
            elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../abseil-cpp")
                set(FETCHCONTENT_SOURCE_DIR_ABSEIL-CPP "${CMAKE_CURRENT_SOURCE_DIR}/../abseil-cpp" CACHE PATH "" FORCE)
                set(FETCHCONTENT_SOURCE_DIR_ABSEIL_CPP "${CMAKE_CURRENT_SOURCE_DIR}/../abseil-cpp" CACHE PATH "" FORCE)
            endif()
            add_subdirectory(third_party/ink-stroke-modeler ink_sm EXCLUDE_FROM_ALL)
        # 2. Check sibling FolioNote repository
        elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/ink-stroke-modeler/CMakeLists.txt")
            set(INK_STROKE_MODELER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/ink-stroke-modeler")
            set(INK_STROKE_MODELER_BUILD_TESTING OFF CACHE BOOL "" FORCE)
            if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/abseil-cpp")
                set(FETCHCONTENT_SOURCE_DIR_ABSEIL-CPP "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/abseil-cpp" CACHE PATH "" FORCE)
                set(FETCHCONTENT_SOURCE_DIR_ABSEIL_CPP "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/abseil-cpp" CACHE PATH "" FORCE)
            endif()
            add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/ink-stroke-modeler" ink_sm EXCLUDE_FROM_ALL)
        else()
            include(FetchContent)
            FetchContent_Declare(
                ink_stroke_modeler
                GIT_REPOSITORY https://github.com/google/ink-stroke-modeler.git
                GIT_TAG main
            )
            set(INK_STROKE_MODELER_BUILD_TESTING OFF CACHE BOOL "" FORCE)
            FetchContent_MakeAvailable(ink_stroke_modeler)
            set(INK_STROKE_MODELER_DIR "${ink_stroke_modeler_SOURCE_DIR}")
        endif()
    endif()
else()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../ink-stroke-modeler")
        set(INK_STROKE_MODELER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../ink-stroke-modeler")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ink-stroke-modeler")
        set(INK_STROKE_MODELER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ink-stroke-modeler")
    elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/ink-stroke-modeler")
        set(INK_STROKE_MODELER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../FolioNote/third_party/ink-stroke-modeler")
    endif()
endif()

# ==============================================================================
# libtess2 (triangulates fills, including self-crossing outlines). It ships no CMake
# file, so SOURCE_SUBDIR points at nothing and the target is defined here.
# ==============================================================================
if(NOT TARGET folio_tess2)
    include(FetchContent)
    FetchContent_Declare(
        libtess2
        GIT_REPOSITORY https://github.com/memononen/libtess2.git
        # Newer than the last release (1.0.2), which loses corners where two sides overlap
        GIT_TAG        cb2755f65ef28b303d9b7c70477dee4f0deef4e0
        SOURCE_SUBDIR  no-cmake
    )
    FetchContent_MakeAvailable(libtess2)
    file(GLOB FOLIO_TESS2_SOURCES "${libtess2_SOURCE_DIR}/Source/*.c")
    add_library(folio_tess2 STATIC ${FOLIO_TESS2_SOURCES})
    target_include_directories(folio_tess2 PUBLIC "${libtess2_SOURCE_DIR}/Include")
    set_target_properties(folio_tess2 PROPERTIES POSITION_INDEPENDENT_CODE ON)
endif()

# ==============================================================================
# FolioSketch Library Target
# ==============================================================================
set(FOLIO_SKETCH_SOURCES
    # Public API
    "${CMAKE_CURRENT_SOURCE_DIR}/src/folio_sketch.cpp"

    # Core Engine
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/ink_engine.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/ink_engine_modeling.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/ink_engine_drawing.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/ink_engine_snapping.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/ink_engine_brushes.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/physics/ink_physics_bridge.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/physics/ink_stroke_finisher.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/curve_smoothing.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/visible_detail.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/stroke_post_processor.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/shape_recognizer.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/shape_polygons.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/shape_templates.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/shapes/shape_geometry.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/effects/snow_simulation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/fill/ink_fill.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/fill/region_fill.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/brush/brush_modulator.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/brush/brush_presets.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/brush/brush_serialization.cpp"

    # Pipeline 1: GPU SDF Capsule Pipeline
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/capsule/ink_capsule_builder.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/capsule/brush_capsule_builder.cpp"

    # Pipeline 2: 2D Vector Outline & Ribbon Pipeline
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/ink_generator_stroke.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/ink_generator_ribbon.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/ink_pen_tip.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/ink_generator_patterns.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/svg_path_reader.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/path_lines.cpp"

    # Pipeline 3: Procreate-Style Raster Dab & Smudge Pipeline
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/raster/ink_raster_builder.cpp"
)

set(FOLIO_SKETCH_HEADERS
    # Public API: the one header an app includes
    "${CMAKE_CURRENT_SOURCE_DIR}/src/folio_sketch.hpp"

    # Core Foundations & Data Types
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/ink_stroke_data.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/ink_config.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/stroke_collision.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/segment_math.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/core/shape_geometry.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/raster/surface_material.hpp"

    # Engine
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/ink_engine.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/stylus_dynamics.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/curve_smoothing.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/visible_detail.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/stroke_post_processor.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing/shape_recognizer.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/brush/brush.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/brush/stamp_shape.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/brush/brush_modulator.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/brush/brush_presets.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/brush/brush_serialization.hpp"

    # Output Pipelines (Capsule, Vector, Raster)
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/capsule/ink_capsule.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/fill/ink_fill.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/ink_path.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/ink_generator.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/path_lines.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/raster/ink_raster.hpp"

    # Internal Headers
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/physics/ink_physics_bridge.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/physics/ink_stroke_finisher.hpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector/ink_pen_tip.hpp"
)

add_library(FolioSketch STATIC
    ${FOLIO_SKETCH_SOURCES}
    ${FOLIO_SKETCH_HEADERS}
)

add_library(FolioSketch::FolioSketch ALIAS FolioSketch)
add_library(Folio::Sketch ALIAS FolioSketch)
add_library(folio_sketch ALIAS FolioSketch)

target_include_directories(FolioSketch
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<INSTALL_INTERFACE:src>
        $<BUILD_INTERFACE:${INK_STROKE_MODELER_DIR}>
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/core"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/engine"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/physics"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/brush"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/engine/post_processing"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/capsule"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/vector"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/pipelines/raster"
)

target_link_libraries(FolioSketch
    PUBLIC
        InkStrokeModeler::stroke_modeler
    PRIVATE
        folio_tess2
)

# Compiler warnings and optimization flags
if(MSVC)
    target_compile_options(FolioSketch PRIVATE /W4 /permissive-)
else()
    # Suppress pedantic / non-standard extension warnings in third-party headers (e.g. abseil __int128)
    target_compile_options(FolioSketch PRIVATE
        $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -Wno-pedantic>
    )
endif()

# --- Vendored SDL3 (static) ---
if(FOLIO_SKETCH_BUILD_INSPECTOR)
    if(NOT TARGET SDL3::SDL3)
        set(SDL_SHARED OFF CACHE BOOL "" FORCE)
        set(SDL_STATIC ON CACHE BOOL "" FORCE)
        set(SDL_TESTS OFF CACHE BOOL "" FORCE)
        set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
        set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
        set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
        set(SDL_UNIX_CONSOLE_BUILD ON CACHE BOOL "" FORCE)
        set(SDL_IBUS OFF CACHE BOOL "" FORCE)
        set(SDL_ANDROID_JAR OFF CACHE BOOL "" FORCE)
        add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL" sdl EXCLUDE_FROM_ALL)
        if(NOT TARGET SDL3::SDL3 AND TARGET SDL3-static)
            add_library(SDL3::SDL3 ALIAS SDL3-static)
        endif()
    endif()
endif()

# ==============================================================================
# Vendored Dear ImGui (SDL3 + OpenGL3 backends)
# ==============================================================================
if(FOLIO_SKETCH_BUILD_INSPECTOR)  # Nothing else uses it
    set(FOLIO_IMGUI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui")
    add_library(imgui STATIC
        "${FOLIO_IMGUI_DIR}/imgui.cpp"
        "${FOLIO_IMGUI_DIR}/imgui_draw.cpp"
        "${FOLIO_IMGUI_DIR}/imgui_tables.cpp"
        "${FOLIO_IMGUI_DIR}/imgui_widgets.cpp"
        "${FOLIO_IMGUI_DIR}/backends/imgui_impl_sdl3.cpp"
        "${FOLIO_IMGUI_DIR}/backends/imgui_impl_opengl3.cpp"
    )
    target_include_directories(imgui PUBLIC "${FOLIO_IMGUI_DIR}" "${FOLIO_IMGUI_DIR}/backends")
    target_compile_definitions(imgui PUBLIC IMGUI_DEFINE_MATH_OPERATORS)
    if(TARGET SDL3::SDL3)
        target_link_libraries(imgui PUBLIC SDL3::SDL3)
    endif()
    if(ANDROID)
        target_compile_definitions(imgui PUBLIC IMGUI_IMPL_OPENGL_ES3)
    else()
        target_sources(imgui PRIVATE "${FOLIO_IMGUI_DIR}/backends/imgui_impl_sdlgpu3.cpp")
    endif()
endif()

# ==============================================================================
# FolioBackends (Optional Hardware Rendering & Compositor Plugs)
# ==============================================================================
# On computers all of it needs SDL3. An app that wants it adds SDL3 before this library.
if(TARGET SDL3::SDL3 OR ANDROID OR IOS)
    add_subdirectory(folio_backends)
else()
    message(STATUS "Folio-Sketch: folio_backends is left out, because there is no SDL3::SDL3")
endif()

# ==============================================================================
# Regression Tests Target
# ==============================================================================
option(FOLIO_SKETCH_BUILD_TESTS "Build Folio-Sketch unit and regression test suite" ON)
if(FOLIO_SKETCH_BUILD_TESTS AND NOT ANDROID AND NOT IOS)
    add_executable(folio_sketch_tests "${CMAKE_CURRENT_SOURCE_DIR}/test/regression_tests.cpp")
    target_link_libraries(folio_sketch_tests PRIVATE folio_sketch)
    target_include_directories(folio_sketch_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
    enable_testing()
    add_test(NAME FolioSketchRegressionTests COMMAND folio_sketch_tests)

    # The public API, used the way an app uses it
    add_executable(folio_api_tests "${CMAKE_CURRENT_SOURCE_DIR}/test/api_tests.cpp")
    target_link_libraries(folio_api_tests PRIVATE folio_sketch)
    add_test(NAME FolioSketchApiTests COMMAND folio_api_tests)

    # Behaviour lock: compares library output with recorded values (see test/golden_tests.cpp).
    add_executable(folio_golden_tests "${CMAKE_CURRENT_SOURCE_DIR}/test/golden_tests.cpp")
    target_link_libraries(folio_golden_tests PRIVATE folio_sketch)
    add_test(NAME FolioSketchGoldenTests
             COMMAND folio_golden_tests "${CMAKE_CURRENT_SOURCE_DIR}/test/golden_values.txt")

    # Compiles the integration example, so the public API it uses cannot silently break.
    if(TARGET folio_backends)
        add_library(folio_sketch_example OBJECT "${CMAKE_CURRENT_SOURCE_DIR}/examples/clean_host_integration.cpp")
        target_link_libraries(folio_sketch_example PRIVATE folio_sketch folio_backends)
        target_include_directories(folio_sketch_example PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endif()

# ==============================================================================
# Inspector: a small drawing app that uses only the public API (see inspector/README.md)
# ==============================================================================
if(FOLIO_SKETCH_BUILD_INSPECTOR AND NOT ANDROID AND NOT IOS)
    # The smallest app that writes
    add_executable(folio_tiny_app "${CMAKE_CURRENT_SOURCE_DIR}/examples/tiny_app.cpp")
    target_link_libraries(folio_tiny_app PRIVATE folio_sketch folio_backends SDL3::SDL3)
endif()

option(FOLIO_SKETCH_BUILD_OLD_INSPECTOR "Also build the old inspector, inspectorV2.0" ON)

# On Android an app has one library called main, so there it is either this one or the old one
if(FOLIO_SKETCH_BUILD_INSPECTOR AND NOT (ANDROID AND FOLIO_SKETCH_BUILD_OLD_INSPECTOR))
    set(FOLIO_NEW_INSPECTOR_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/main.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/app.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/input.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/live_data.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/live_ink.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/page.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/panel.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/playback.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/screen.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/widgets.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/brushes_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/modeler_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/performance_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/post_process_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/recognizer_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/shapes_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/speed_test.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/stroke_data_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/vector_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/rendering_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tabs/width_tab.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tools/bucket_tool.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tools/eraser_tool.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tools/pen_tool.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspector/tools/shape_tool.cpp"
    )
    if(ANDROID)
        add_library(main SHARED ${FOLIO_NEW_INSPECTOR_SOURCES}
            "${CMAKE_CURRENT_SOURCE_DIR}/inspector/painter_opengl.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/inspector/android/pen_input.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/inspector/android/screen_times.cpp")
        target_link_libraries(main PRIVATE folio_sketch folio_backends SDL3::SDL3 imgui GLESv3 EGL log)
        target_include_directories(main PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    else()
        add_executable(folio_inspector ${FOLIO_NEW_INSPECTOR_SOURCES}
            "${CMAKE_CURRENT_SOURCE_DIR}/inspector/painter_sdl_gpu.cpp")
        target_link_libraries(folio_inspector PRIVATE folio_sketch folio_backends SDL3::SDL3 imgui)
        target_include_directories(folio_inspector PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endif()

# ==============================================================================
# Interactive Inking Diagnostic Playground & Inspector (folio_ink_inspector)
# Standalone demo + test app. SDL3 and Dear ImGui are vendored in third_party/.
# Defined BEFORE the test suite so it is the primary/default runnable target.
# ==============================================================================
if(FOLIO_SKETCH_BUILD_INSPECTOR AND FOLIO_SKETCH_BUILD_OLD_INSPECTOR)
    # --- OpenGL / GLES ---
    if(NOT ANDROID)
        find_package(OpenGL REQUIRED)
    endif()

    set(FOLIO_INSPECTOR_SOURCES
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/input_manager.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/layer_manager.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/inspector_gui.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/diagnostics_overlay.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_modeler.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_dynamics.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_postprocessing.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_shape_snapping.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_shapes.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_fun_brushes.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_pro_studio.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_stroke_data.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_vector.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/ui/tabs/tab_writing_test.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/writing_test.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/testbed/testbed_samples.cpp"
    )

    if(ANDROID)
        # Android FolioHostActivity loads libmain.so and executes SDL_main
        list(APPEND FOLIO_INSPECTOR_SOURCES
            "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/main.cpp"
        )
        add_library(main SHARED ${FOLIO_INSPECTOR_SOURCES})
        set_target_properties(main PROPERTIES
            C_VISIBILITY_PRESET default
            CXX_VISIBILITY_PRESET default
            VISIBILITY_INLINES_HIDDEN 0
        )
        set(INSPECTOR_TARGET main)
    else()
        list(APPEND FOLIO_INSPECTOR_SOURCES
            "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0/main.cpp"
        )
        add_executable(folio_ink_inspector ${FOLIO_INSPECTOR_SOURCES})
        set(INSPECTOR_TARGET folio_ink_inspector)
    endif()

    target_include_directories(${INSPECTOR_TARGET} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_SOURCE_DIR}/folio_backends"
        "${CMAKE_CURRENT_SOURCE_DIR}/inspectorV2.0"
    )
    if(ANDROID)
        target_link_libraries(${INSPECTOR_TARGET} PRIVATE folio_sketch -Wl,--whole-archive folio_backends -Wl,--no-whole-archive SDL3::SDL3 imgui)
    else()
        target_link_libraries(${INSPECTOR_TARGET} PRIVATE folio_sketch folio_backends SDL3::SDL3 imgui)
    endif()
    if(ANDROID)
        find_library(ANDROID_LOG_LIB log)
        find_library(ANDROID_LIB android)
        find_library(ANDROID_GLES3_LIB GLESv3)
        find_library(ANDROID_EGL_LIB EGL)
        target_compile_definitions(${INSPECTOR_TARGET} PRIVATE IMGUI_IMPL_OPENGL_ES3)
        # It draws into a front buffer that is upside down
        target_compile_definitions(imgui PRIVATE FOLIO_IMGUI_FLIP_Y)
        target_link_libraries(${INSPECTOR_TARGET} PRIVATE
            ${ANDROID_LOG_LIB}
            ${ANDROID_LIB}
            ${ANDROID_GLES3_LIB}
            ${ANDROID_EGL_LIB}
        )
    else()
        target_link_libraries(${INSPECTOR_TARGET} PRIVATE OpenGL::GL)
        if(WIN32)
            target_link_libraries(${INSPECTOR_TARGET} PRIVATE dwmapi ole32 oleaut32 shell32 winspool)
        endif()
    endif()

    if(NOT ANDROID)
        set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY VS_STARTUP_PROJECT folio_ink_inspector)
    endif()
endif()
