cmake_minimum_required(VERSION 3.20)
project(FolioBackends VERSION 1.0.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(FOLIO_BACKENDS_COMMON_SOURCES
    common/log.cpp
    common/display_surface_transform.cpp
)

# Apple no longer supports OpenGL. SDL GPU draws there, with Metal.
if(NOT APPLE)
    list(APPEND FOLIO_BACKENDS_COMMON_SOURCES
        common/gl_capsule_renderer.cpp
        common/gl_loader.cpp
        common/gl_raster_dab_renderer.cpp
        common/gl_fill_renderer.cpp
        common/gl_program.cpp
    )
endif()

set(FOLIO_BACKENDS_SDL_GPU_SOURCES
    sdl_gpu/sdl_gpu_presenter.cpp
    sdl_gpu/sdl_gpu_ink_renderer.cpp
)
set(FOLIO_BACKENDS_SDL_GPU_HEADERS
    sdl_gpu/sdl_gpu_presenter.hpp
    sdl_gpu/sdl_gpu_ink_renderer.hpp
    sdl_gpu/sdl_gpu_shaders.hpp
)

set(FOLIO_BACKENDS_COMMON_HEADERS
    common/coat_plan.hpp
    common/gl_capsule_renderer.hpp
    common/gl_loader.hpp
    common/log.hpp
    common/gl_raster_dab_renderer.hpp
    common/gl_fill_renderer.hpp
    common/gl_program.hpp
    common/front_layer.hpp
    common/display_surface_transform.hpp
    common/surface_presenter.hpp
)

if(ANDROID)
    set(FOLIO_BACKENDS_PLATFORM_SOURCES
        android/android_frontbuffer.cpp
        android/folio_android_jni.cpp
        android/front_layer.cpp
    )
    set(FOLIO_BACKENDS_PLATFORM_HEADERS
        android/android_frontbuffer.hpp
    )
elseif(IOS)
    set(FOLIO_BACKENDS_PLATFORM_SOURCES
        ios/ios_presenter.cpp
        common/front_layer_none.cpp
    )
    set(FOLIO_BACKENDS_PLATFORM_HEADERS
        ios/ios_presenter.hpp
    )
    if(TARGET SDL3::SDL3)
        list(APPEND FOLIO_BACKENDS_PLATFORM_SOURCES ${FOLIO_BACKENDS_SDL_GPU_SOURCES})
        list(APPEND FOLIO_BACKENDS_PLATFORM_HEADERS ${FOLIO_BACKENDS_SDL_GPU_HEADERS})
    endif()
elseif(APPLE)
    # Mac
    set(FOLIO_BACKENDS_PLATFORM_SOURCES
        common/front_layer_none.cpp
        ${FOLIO_BACKENDS_SDL_GPU_SOURCES}
    )
    set(FOLIO_BACKENDS_PLATFORM_HEADERS
        ${FOLIO_BACKENDS_SDL_GPU_HEADERS}
    )
else()
    # Shared Desktop (Linux & Windows)
    set(FOLIO_BACKENDS_PLATFORM_SOURCES
        desktop/desktop_presenter.cpp
        common/front_layer_none.cpp
        ${FOLIO_BACKENDS_SDL_GPU_SOURCES}
    )
    set(FOLIO_BACKENDS_PLATFORM_HEADERS
        desktop/desktop_presenter.hpp
        ${FOLIO_BACKENDS_SDL_GPU_HEADERS}
    )
endif()

add_library(folio_backends STATIC
    ${FOLIO_BACKENDS_COMMON_SOURCES}
    ${FOLIO_BACKENDS_COMMON_HEADERS}
    ${FOLIO_BACKENDS_PLATFORM_SOURCES}
    ${FOLIO_BACKENDS_PLATFORM_HEADERS}
)

add_library(Folio::Backends ALIAS folio_backends)

target_include_directories(folio_backends
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/..>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../src>
        $<INSTALL_INTERFACE:src>
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../src"
)

target_link_libraries(folio_backends
    PUBLIC
        folio_sketch
)

if(TARGET SDL3::SDL3)
    target_link_libraries(folio_backends PRIVATE SDL3::SDL3)
endif()

if(ANDROID)
    find_library(ANDROID_LOG_LIB log)
    find_library(ANDROID_LIB android)
    find_library(ANDROID_GLES3_LIB GLESv3)
    find_library(ANDROID_EGL_LIB EGL)
    target_link_libraries(folio_backends PRIVATE
        ${ANDROID_LOG_LIB}
        ${ANDROID_LIB}
        ${ANDROID_GLES3_LIB}
        ${ANDROID_EGL_LIB}
    )
elseif(NOT APPLE)
    find_package(OpenGL REQUIRED)
    target_link_libraries(folio_backends PRIVATE OpenGL::GL)
endif()
