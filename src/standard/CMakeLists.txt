# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

add_library(granit_standard STATIC
  canvas/canvas.cpp
  debug/debug_draw.cpp
  debug/debug_world.cpp
  environment/environment.cpp
  forward/opaque.cpp
  forward/unlit.cpp
  lighting/lighting.cpp
  material/surface.cpp
  picking/picking.cpp
  post/post.cpp
  shadow/shadow.cpp
  shadow/shadow_cache.cpp
  text/text.cpp)
add_library(granit::standard ALIAS granit_standard)
set_target_properties(granit_standard PROPERTIES EXPORT_NAME standard POSITION_INDEPENDENT_CODE ON)
target_link_libraries(granit_standard PUBLIC granit::rendering)
caors_target_warnings(granit_standard LEVEL STRICT WARNINGS_AS_ERRORS ON)
target_sources(granit_standard PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES
    "${root}/include/granit/standard/canvas/canvas.h"
    "${root}/include/granit/standard/debug/debug_draw.h"
    "${root}/include/granit/standard/environment/environment.h"
    "${root}/include/granit/standard/forward/forward.h"
    "${root}/include/granit/standard/forward/opaque.h"
    "${root}/include/granit/standard/forward/unlit.h"
    "${root}/include/granit/standard/hlsl/canvas_image.hlsl"
    "${root}/include/granit/standard/hlsl/canvas_solid.hlsl"
    "${root}/include/granit/standard/hlsl/canvas_vertex.hlsl"
    "${root}/include/granit/standard/hlsl/canvas_world.hlsl"
    "${root}/include/granit/standard/hlsl/cast.hlsl"
    "${root}/include/granit/standard/hlsl/encode_srgb.hlsl"
    "${root}/include/granit/standard/hlsl/environment.hlsli"
    "${root}/include/granit/standard/hlsl/filmic.hlsl"
    "${root}/include/granit/standard/hlsl/forward.hlsl"
    "${root}/include/granit/standard/hlsl/forward_blend.hlsl"
    "${root}/include/granit/standard/hlsl/fullscreen.hlsl"
    "${root}/include/granit/standard/hlsl/fxaa.hlsl"
    "${root}/include/granit/standard/hlsl/ibl.hlsl"
    "${root}/include/granit/standard/hlsl/ibl.hlsli"
    "${root}/include/granit/standard/hlsl/ibl_blend.hlsl"
    "${root}/include/granit/standard/hlsl/lighting.hlsli"
    "${root}/include/granit/standard/hlsl/mesh.hlsl"
    "${root}/include/granit/standard/hlsl/pbr.hlsli"
    "${root}/include/granit/standard/hlsl/pick_vertex.hlsl"
    "${root}/include/granit/standard/hlsl/shadow_filter.hlsli"
    "${root}/include/granit/standard/hlsl/shadow_ibl.hlsl"
    "${root}/include/granit/standard/hlsl/shadow_ibl_blend.hlsl"
    "${root}/include/granit/standard/hlsl/shadowed.hlsl"
    "${root}/include/granit/standard/hlsl/shadowed_blend.hlsl"
    "${root}/include/granit/standard/hlsl/sky.hlsl"
    "${root}/include/granit/standard/hlsl/sky_vertex.hlsl"
    "${root}/include/granit/standard/hlsl/surface.hlsli"
    "${root}/include/granit/standard/hlsl/unlit.hlsl"
    "${root}/include/granit/standard/lighting/lighting.h"
    "${root}/include/granit/standard/material/surface.h"
    "${root}/include/granit/standard/picking/picking.h"
    "${root}/include/granit/standard/post/post.h"
    "${root}/include/granit/standard/shadow/shadow.h"
    "${root}/include/granit/standard/text/text.h"
    "${root}/include/granit/integrations/imgui/renderer.h")
install(TARGETS granit_standard EXPORT GranitStandard
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
