# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)

get_filename_component(granit_repo "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
include("${granit_repo}/cmake/granit_version.cmake")

project(
  granit
  VERSION "${GRANIT_PROJECT_VERSION}"
  DESCRIPTION "Multi-backend C++20 rendering library"
  LANGUAGES C CXX
)

if(NOT DEFINED granit_legacy_top_level)
  set(granit_legacy_top_level ${PROJECT_IS_TOP_LEVEL})
  set(granit_legacy_binary_dir "${CMAKE_CURRENT_BINARY_DIR}")
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake" "${granit_repo}/cmake" "${granit_repo}/cmake/toolchain")

include(granit_options)
include(granit_platform)
include(CTest)
include(granit_features)

include(granit_validation)
include(granit_utility)
include(granit_asset_paths)
include(granit_integration_dependencies)

if(GRANIT_NEEDS_SHADER_TOOLCHAIN)
  include(granit_shader_toolchain)
  granit_find_shader_toolchain()
endif()

set(
  GRANIT_INSTALL_CMAKEDIR
  "${CMAKE_INSTALL_LIBDIR}/cmake/granit"
  CACHE STRING
  "Granit CMake 包配置安装目录"
)

if(GRANIT_NEEDS_SDL3)
  granit_prepare_sdl3_dependency()
endif()
if(GRANIT_NEEDS_IMGUI)
  granit_prepare_imgui_dependency()
endif()

add_subdirectory("${granit_repo}/3rd" "${CMAKE_CURRENT_BINARY_DIR}/3rd")
include(granit_test_dependencies)
include(granit_shader_assets)
include(granit_build_assets)
add_subdirectory(src)

if(GRANIT_NEEDS_TOOLS)
  add_subdirectory(tools)
  if(TARGET granit_asset_tool)
    granit_prepare_runtime_shader_libraries()
  endif()
  if(GRANIT_TESTING_ENABLED OR GRANIT_BUILD_BENCHMARKS)
    granit_prepare_test_shader_assets()
  endif()
endif()

if(GRANIT_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()
if(GRANIT_TESTING_ENABLED)
  add_subdirectory(tests)
endif()
if(GRANIT_BUILD_BENCHMARKS)
  add_subdirectory(benchmarks)
endif()

granit_apply_cmake_target_folder("${CMAKE_CURRENT_SOURCE_DIR}")

include(granit_package)
