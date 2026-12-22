# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(layout_consumer LANGUAGES CXX)
find_package(GranitMaterialLayout CONFIG REQUIRED)
if(TARGET granit::gpu OR TARGET granit::shader_tools OR TARGET slang::slang)
  message(FATAL_ERROR "独立布局包引入了设备或编译器")
endif()
add_executable(layout_consumer main.cpp)
target_link_libraries(layout_consumer PRIVATE granit::material_layout)
if(ORDER STREQUAL "runtime")
  find_package(Granit CONFIG REQUIRED COMPONENTS rendering)
  find_package(GranitShaderTools CONFIG REQUIRED)
elseif(ORDER STREQUAL "tools")
  find_package(GranitShaderTools CONFIG REQUIRED)
  find_package(Granit CONFIG REQUIRED COMPONENTS rendering)
endif()
