# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)

project(granit DESCRIPTION "Granit GPU and rendering" LANGUAGES CXX)

# 作为子项目时沿用宿主配置，不自动启用测试或构建宿主工具。
if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
  option(GRANIT_BUILD_SHADER_TOOLS "同时构建本机着色器工具" OFF)
endif()

include(cmake/dependencies/granit.cmake)
set(granit_root_top_level "${PROJECT_IS_TOP_LEVEL}")
add_subdirectory(src/gpu)
if(PROJECT_IS_TOP_LEVEL AND GRANIT_BUILD_SHADER_TOOLS)
  if(CMAKE_CROSSCOMPILING)
    message(FATAL_ERROR "交叉编译时请单独用宿主工具链配置 src/shader_tools")
  endif()
  add_subdirectory(src/shader_tools)
endif()
