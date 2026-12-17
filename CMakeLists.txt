# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)

project(granit DESCRIPTION "Granit GPU and rendering" LANGUAGES CXX)

# 作为子项目时沿用宿主配置，不自动启用测试或构建宿主工具。
if(PROJECT_IS_TOP_LEVEL)
  # 让源码依赖与宿主共享运行目录，多配置生成器会自动追加配置名。
  if(NOT EMSCRIPTEN AND NOT DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
  endif()
  include(CTest)
  option(GRANIT_BUILD_EXAMPLES "构建桌面示例" OFF)
  option(GRANIT_BUILD_SHADER_TOOLS "同时构建本机着色器工具" OFF)
endif()

include(cmake/dependencies/granit.cmake)
set(granit_root_top_level "${PROJECT_IS_TOP_LEVEL}")
add_subdirectory(src/gpu)
if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING AND NOT CMAKE_CROSSCOMPILING AND TARGET caors::profiling)
  add_executable(granit_profile_benchmark EXCLUDE_FROM_ALL tests/profiling/benchmark.cpp)
  target_link_libraries(granit_profile_benchmark PRIVATE granit::gpu caors::profiling)
  caors_target_warnings(granit_profile_benchmark LEVEL STRICT WARNINGS_AS_ERRORS ON)
endif()
if(PROJECT_IS_TOP_LEVEL AND GRANIT_BUILD_SHADER_TOOLS)
  if(CMAKE_CROSSCOMPILING)
    message(FATAL_ERROR "交叉编译时请单独用宿主工具链配置 src/shader_tools")
  endif()
  add_subdirectory(src/shader_tools)
endif()
if(PROJECT_IS_TOP_LEVEL AND GRANIT_BUILD_EXAMPLES)
  if(EMSCRIPTEN)
    message(FATAL_ERROR "Model Viewer 当前仅支持桌面平台，请关闭 GRANIT_BUILD_EXAMPLES")
  endif()
  add_subdirectory(examples/model_viewer)
endif()
