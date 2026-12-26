# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

add_library(granit_rendering STATIC
  draw.cpp
  geometry.cpp
  geometry_upload.cpp
  material.cpp
  pipeline.cpp
  scene.cpp
  view.cpp)
add_library(granit::rendering ALIAS granit_rendering)
set_target_properties(granit_rendering PROPERTIES EXPORT_NAME rendering POSITION_INDEPENDENT_CODE ON)
target_link_libraries(granit_rendering PUBLIC granit::render_graph granit::gpu
  granit::material_layout caors::math caors::identity)
granit_use_caors_component(granit_rendering PUBLIC containers)
caors_target_warnings(granit_rendering LEVEL STRICT WARNINGS_AS_ERRORS ON)
target_sources(granit_rendering PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES
    "${root}/include/granit/rendering/draw.h"
    "${root}/include/granit/rendering/geometry.h"
    "${root}/include/granit/rendering/geometry_upload.h"
    "${root}/include/granit/integrations/caors/compound_async.h"
    "${root}/include/granit/integrations/caors/geometry_async.h"
    "${root}/include/granit/integrations/caors/rendering_async.h"
    "${root}/include/granit/rendering/material.h"
    "${root}/include/granit/rendering/pipeline.h"
    "${root}/include/granit/rendering/scene.h"
    "${root}/include/granit/rendering/view.h")
install(TARGETS granit_rendering EXPORT GranitRendering
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

caors_set_target_folder(granit_rendering "Granit")
