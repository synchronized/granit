# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_headless LANGUAGES CXX)
if(NOT TARGET granit::gpu)
  find_package(Granit CONFIG REQUIRED)
endif()

if(NOT TARGET caors::async)
  find_package(caors CONFIG REQUIRED COMPONENTS async)
endif()

function(add_headless name component)
  add_executable(granit_${name} ${name}.cpp)
  target_link_libraries(granit_${name} PRIVATE granit::${component} caors::async)
  if(COMMAND caors_target_warnings)
    caors_target_warnings(granit_${name} LEVEL STRICT WARNINGS_AS_ERRORS ON)
  endif()
endfunction()

add_headless(gpu_minimal gpu)
add_headless(graph_minimal render_graph)
if(GRANIT_STANDARD_SHADER_HEADER OR TARGET granit_viewer_shaders)
  if(NOT TARGET granit::standard)
    find_package(Granit CONFIG REQUIRED COMPONENTS standard)
  endif()
  add_headless(forward_rendering standard)
  if(GRANIT_STANDARD_SHADER_HEADER)
    configure_file("${GRANIT_STANDARD_SHADER_HEADER}" generated/standard.h COPYONLY)
    target_include_directories(granit_forward_rendering PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
  else()
    add_dependencies(granit_forward_rendering granit_viewer_shaders)
    target_include_directories(granit_forward_rendering PRIVATE
      "${CMAKE_CURRENT_BINARY_DIR}/../model_viewer/generated")
  endif()
endif()

if(BUILD_TESTING AND GRANIT_GPU_TEST_LIVE)
  enable_testing()
  include(tests/checks.cmake)
endif()
