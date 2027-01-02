# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

add_library(granit_standard STATIC
  canvas/canvas.cpp
  debug/debug_draw.cpp
  debug/debug_world.cpp
  environment/environment.cpp
  forward/opaque.cpp
  forward/renderer.cpp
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
if(granit_cpu_trace)
  target_link_libraries(granit_standard PRIVATE caors::profiling)
endif()
caors_target_warnings(granit_standard LEVEL STRICT WARNINGS_AS_ERRORS ON)
target_sources(granit_standard PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES
    "${root}/include/granit/integrations/caors/standard_async.h"
    "${root}/include/granit/standard/canvas/canvas.h"
    "${root}/include/granit/standard/debug/debug_draw.h"
    "${root}/include/granit/standard/environment/environment.h"
    "${root}/include/granit/standard/forward/forward.h"
    "${root}/include/granit/standard/forward/opaque.h"
    "${root}/include/granit/standard/forward/unlit.h"
    "${root}/include/granit/standard/slang/canvas_image.slang"
    "${root}/include/granit/standard/slang/canvas_solid.slang"
    "${root}/include/granit/standard/slang/canvas_vertex.slang"
    "${root}/include/granit/standard/slang/canvas_world.slang"
    "${root}/include/granit/standard/slang/cast.slangh"
    "${root}/include/granit/standard/slang/mask_pass.slangh"
    "${root}/include/granit/standard/slang/masked_cast.slang"
    "${root}/include/granit/standard/slang/masked_depth_cast.slang"
    "${root}/include/granit/standard/slang/masked_pick.slang"
    "${root}/include/granit/standard/slang/masked_pick_vertex.slang"
    "${root}/include/granit/standard/slang/pick_vertex.slangh"
    "${root}/include/granit/standard/slang/cast.slang"
    "${root}/include/granit/standard/slang/depth_cast.slang"
    "${root}/include/granit/standard/slang/encode_srgb.slang"
    "${root}/include/granit/standard/slang/effects.slangh"
    "${root}/include/granit/standard/slang/environment.slangh"
    "${root}/include/granit/standard/slang/filmic.slang"
    "${root}/include/granit/standard/slang/forward.slang"
    "${root}/include/granit/standard/slang/fullscreen.slang"
    "${root}/include/granit/standard/slang/fxaa.slang"
    "${root}/include/granit/standard/slang/ibl.slang"
    "${root}/include/granit/standard/slang/ibl.slangh"
    "${root}/include/granit/standard/slang/lighting.slangh"
    "${root}/include/granit/standard/slang/textured_forward.slang"
    "${root}/include/granit/standard/slang/textured_ibl.slang"
    "${root}/include/granit/standard/slang/textured_mesh.slang"
    "${root}/include/granit/standard/slang/textured_shadow_ibl.slang"
    "${root}/include/granit/standard/slang/textured_depth_ibl.slang"
    "${root}/include/granit/standard/slang/textured_cube_ibl.slang"
    "${root}/include/granit/standard/slang/textured_shadowed.slang"
    "${root}/include/granit/standard/slang/uv_ibl.slang"
    "${root}/include/granit/standard/slang/uv_forward.slang"
    "${root}/include/granit/standard/slang/uv_shadowed.slang"
    "${root}/include/granit/standard/slang/uv_shadow_ibl.slang"
    "${root}/include/granit/standard/slang/uv_depth_ibl.slang"
    "${root}/include/granit/standard/slang/uv_cube_ibl.slang"
    "${root}/include/granit/standard/slang/mapped_mesh.slang"
    "${root}/include/granit/standard/slang/mapped_direct.slangh"
    "${root}/include/granit/standard/slang/mapped_ibl.slang"
    "${root}/include/granit/standard/slang/mapped_forward.slang"
    "${root}/include/granit/standard/slang/mapped_shadowed.slang"
    "${root}/include/granit/standard/slang/mapped_shadow_ibl.slang"
    "${root}/include/granit/standard/slang/mapped_depth_ibl.slang"
    "${root}/include/granit/standard/slang/mapped_cube_ibl.slang"
    "${root}/include/granit/standard/slang/maps.slangh"
    "${root}/include/granit/standard/slang/skin.slangh"
    "${root}/include/granit/standard/slang/skin_cast.slang"
    "${root}/include/granit/standard/slang/skin_mapped_mesh.slang"
    "${root}/include/granit/standard/slang/skin_masked_cast.slang"
    "${root}/include/granit/standard/slang/skin_masked_pick_vertex.slang"
    "${root}/include/granit/standard/slang/skin_mesh.slang"
    "${root}/include/granit/standard/slang/skin_pick_vertex.slang"
    "${root}/include/granit/standard/slang/skin_textured_mesh.slang"
    "${root}/include/granit/standard/slang/vat_cast.slang"
    "${root}/include/granit/standard/slang/vat_mapped_mesh.slang"
    "${root}/include/granit/standard/slang/vat_masked_cast.slang"
    "${root}/include/granit/standard/slang/vat_masked_pick_vertex.slang"
    "${root}/include/granit/standard/slang/vat_mesh.slang"
    "${root}/include/granit/standard/slang/vat_pick_vertex.slang"
    "${root}/include/granit/standard/slang/vat_textured_mesh.slang"
    "${root}/include/granit/standard/slang/mesh.slangh"
    "${root}/include/granit/standard/slang/mesh.slang"
    "${root}/include/granit/standard/slang/pbr.slangh"
    "${root}/include/granit/standard/slang/pick_vertex.slang"
    "${root}/include/granit/standard/slang/shadow_filter.slangh"
    "${root}/include/granit/standard/slang/shadow_ibl.slang"
    "${root}/include/granit/standard/slang/depth_ibl.slang"
    "${root}/include/granit/standard/slang/cube_ibl.slang"
    "${root}/include/granit/standard/slang/shadowed.slang"
    "${root}/include/granit/standard/slang/sky.slang"
    "${root}/include/granit/standard/slang/sky_vertex.slang"
    "${root}/include/granit/standard/slang/surface.slangh"
    "${root}/include/granit/standard/slang/unlit.slang"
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

caors_set_target_folder(granit_standard "Granit")
