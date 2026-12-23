# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

add_library(granit_material_layout STATIC layout.cpp surface_layout.cpp)
add_library(granit::material_layout ALIAS granit_material_layout)
set_target_properties(granit_material_layout PROPERTIES
  EXPORT_NAME material_layout POSITION_INDEPENDENT_CODE ON)
target_compile_features(granit_material_layout PUBLIC cxx_std_20)
target_link_libraries(granit_material_layout PUBLIC caors::base caors::math caors::identity caors::containers)
caors_target_warnings(granit_material_layout LEVEL STRICT WARNINGS_AS_ERRORS ON)
caors_set_target_folder(granit_material_layout "Granit")
target_sources(granit_material_layout PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES "${root}/include/granit/gpu/vertex_layout.h"
    "${root}/include/granit/standard/forward/layout.h"
    "${root}/include/granit/standard/material/surface_layout.h"
    ${granit_shader_headers} "${root}/include/granit/rendering/material_layout.h")
install(TARGETS granit_material_layout EXPORT GranitMaterialLayout FILE_SET HEADERS)
