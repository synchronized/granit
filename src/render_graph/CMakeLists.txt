# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

add_library(granit_render_graph STATIC graph.cpp ranges.cpp compile.cpp recording.cpp execution.cpp)
add_library(granit::render_graph ALIAS granit_render_graph)
set_target_properties(granit_render_graph PROPERTIES EXPORT_NAME render_graph POSITION_INDEPENDENT_CODE ON)
target_link_libraries(granit_render_graph PUBLIC granit::gpu)
granit_use_caors_component(granit_render_graph PUBLIC containers)
if(granit_cpu_trace)
  target_link_libraries(granit_render_graph PRIVATE caors::profiling)
endif()
caors_target_warnings(granit_render_graph LEVEL STRICT WARNINGS_AS_ERRORS ON)
target_sources(granit_render_graph PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES "${root}/include/granit/render_graph/graph.h")
install(TARGETS granit_render_graph EXPORT Granit
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")

caors_set_target_folder(granit_render_graph "Granit")
