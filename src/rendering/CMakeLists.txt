# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

add_library(granit_rendering STATIC picking.cpp debug_world.cpp debug_draw.cpp text.cpp canvas.cpp post.cpp geometry.cpp environment.cpp material.cpp scene.cpp draw.cpp pipeline.cpp unlit.cpp opaque.cpp lighting.cpp shadow.cpp shadow_cache.cpp)
add_library(granit::rendering ALIAS granit_rendering)
set_target_properties(granit_rendering PROPERTIES EXPORT_NAME rendering POSITION_INDEPENDENT_CODE ON)
target_link_libraries(granit_rendering PUBLIC granit::render_graph granit::gpu caors::math caors::containers)
caors_target_warnings(granit_rendering LEVEL STRICT WARNINGS_AS_ERRORS ON)
target_sources(granit_rendering PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES "${root}/include/granit/integrations/imgui/renderer.h"
    "${root}/include/granit/rendering/geometry.h"
    "${root}/include/granit/rendering/material.h"
    "${root}/include/granit/rendering/scene.h"
    "${root}/include/granit/rendering/draw.h"
    "${root}/include/granit/rendering/pipeline.h"
    "${root}/include/granit/rendering/unlit.h"
    "${root}/include/granit/rendering/post.h"
    "${root}/include/granit/rendering/canvas.h"
    "${root}/include/granit/rendering/text.h"
    "${root}/include/granit/rendering/debug_draw.h"
    "${root}/include/granit/rendering/picking.h"
    "${root}/include/granit/rendering/hlsl/canvas_vertex.hlsl"
    "${root}/include/granit/rendering/hlsl/canvas_world.hlsl"
    "${root}/include/granit/rendering/hlsl/pick_vertex.hlsl"
    "${root}/include/granit/rendering/hlsl/canvas_image.hlsl"
    "${root}/include/granit/rendering/hlsl/canvas_solid.hlsl"
    "${root}/include/granit/rendering/hlsl/fullscreen.hlsl"
    "${root}/include/granit/rendering/hlsl/filmic.hlsl"
    "${root}/include/granit/rendering/hlsl/fxaa.hlsl"
    "${root}/include/granit/rendering/hlsl/encode_srgb.hlsl"
    "${root}/include/granit/rendering/forward.h"
    "${root}/include/granit/rendering/opaque.h"
    "${root}/include/granit/rendering/environment.h"
    "${root}/include/granit/rendering/lighting.h"
    "${root}/include/granit/rendering/shadow.h"
    "${root}/include/granit/rendering/hlsl/lighting.hlsli"
    "${root}/include/granit/rendering/hlsl/pbr.hlsli"
    "${root}/include/granit/rendering/hlsl/mesh.hlsl"
    "${root}/include/granit/rendering/hlsl/cast.hlsl"
    "${root}/include/granit/rendering/hlsl/shadowed.hlsl"
    "${root}/include/granit/rendering/hlsl/sky_vertex.hlsl"
    "${root}/include/granit/rendering/hlsl/sky.hlsl"
    "${root}/include/granit/rendering/hlsl/ibl.hlsl"
    "${root}/include/granit/rendering/hlsl/ibl.hlsli"
    "${root}/include/granit/rendering/hlsl/shadow_ibl.hlsl"
    "${root}/include/granit/rendering/hlsl/environment.hlsli"
    "${root}/include/granit/rendering/hlsl/shadow_filter.hlsli"
    "${root}/include/granit/rendering/hlsl/forward.hlsl"
    "${root}/include/granit/rendering/hlsl/forward_blend.hlsl"
    "${root}/include/granit/rendering/hlsl/shadowed_blend.hlsl"
    "${root}/include/granit/rendering/hlsl/ibl_blend.hlsl"
    "${root}/include/granit/rendering/hlsl/shadow_ibl_blend.hlsl"
    "${root}/include/granit/rendering/hlsl/surface.hlsli"
    "${root}/include/granit/rendering/hlsl/unlit.hlsl")
install(TARGETS granit_rendering EXPORT GranitRendering
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
