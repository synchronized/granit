# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

add_library(granit_rendering STATIC geometry.cpp material.cpp)
add_library(granit::rendering ALIAS granit_rendering)
set_target_properties(granit_rendering PROPERTIES EXPORT_NAME rendering POSITION_INDEPENDENT_CODE ON)
target_link_libraries(granit_rendering PUBLIC granit::gpu)
caors_target_warnings(granit_rendering LEVEL STRICT WARNINGS_AS_ERRORS ON)
target_sources(granit_rendering PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES "${root}/include/granit/rendering/geometry.h"
    "${root}/include/granit/rendering/material.h")
install(TARGETS granit_rendering EXPORT GranitGPU
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
