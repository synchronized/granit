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
include(GNUInstallDirs)
include(cmake/granit_imgui.cmake)
set(root "${CMAKE_CURRENT_SOURCE_DIR}")
caors_detect_compiler(PREFIX gpu_cxx LANGUAGE CXX)
caors_resolve_linkage(OUT_VAR linkage REQUEST AUTO)
if(granit_platform_SYSTEM STREQUAL "Emscripten")
  set(backend WEBGPU)
else()
  set(backend VULKAN)
endif()

# 仅启用采集的构建引入 CPU 客户端。静态图实现也要解析同一客户端。
set(granit_cpu_trace OFF)
if(NOT backend STREQUAL "WEBGPU" AND TARGET caors::profiling)
  get_target_property(profile_defs caors::profiling INTERFACE_COMPILE_DEFINITIONS)
  if("CAORS_PROFILE_TRACY" IN_LIST profile_defs)
    if(linkage STREQUAL "SHARED")
      get_target_property(client_type Tracy::TracyClient TYPE)
      if(NOT client_type STREQUAL "SHARED_LIBRARY")
        message(FATAL_ERROR "共享 Granit 与宿主需共用 Tracy Client，请配置 TRACY_STATIC=OFF")
      endif()
    endif()
    set(granit_cpu_trace ON)
  endif()
endif()

# 预生成标准着色器时，示例不需要构建本机编译器。
set(granit_host_tools OFF)
if(PROJECT_IS_TOP_LEVEL AND (GRANIT_BUILD_SHADER_TOOLS OR
    (GRANIT_BUILD_EXAMPLES AND NOT GRANIT_STANDARD_SHADER_HEADER)))
  if(CMAKE_CROSSCOMPILING)
    message(FATAL_ERROR "交叉编译请单独配置 src/shader_tools，示例使用 GRANIT_STANDARD_SHADER_HEADER")
  endif()
  set(granit_host_tools ON)
  enable_language(C)
  include(cmake/dependencies/slang.cmake)
endif()

add_subdirectory(src)
include(cmake/packaging/install.cmake)
if(granit_host_tools)
  add_subdirectory(tools)
endif()
if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING)
  add_subdirectory(tests)
endif()
if(PROJECT_IS_TOP_LEVEL AND GRANIT_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()
