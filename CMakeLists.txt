# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)

include("${CMAKE_CURRENT_LIST_DIR}/cmake/granit_version.cmake")

project(
  granit
  VERSION "${GRANIT_PROJECT_VERSION}"
  DESCRIPTION "Multi-backend C++20 rendering library"
  LANGUAGES C CXX
)

# 保留已发布产品的根入口和 preset。重建工程从 src/gpu 独立配置。
set(granit_legacy_top_level ${PROJECT_IS_TOP_LEVEL})
set(granit_legacy_binary_dir "${CMAKE_CURRENT_BINARY_DIR}")
add_subdirectory(legacy)
if(BUILD_TESTING)
  enable_testing()
endif()
