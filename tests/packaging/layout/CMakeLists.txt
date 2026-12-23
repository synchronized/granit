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
if(ORDER STREQUAL "verify_runtime")
  # 已导入的布局目标也必须校验签名。拒绝错包后应能重新查找兼容组件。
  get_target_property(signature granit::material_layout GRANIT_LAYOUT_SIGNATURE)
  set_property(TARGET granit::material_layout PROPERTY GRANIT_LAYOUT_SIGNATURE incompatible)
  find_package(Granit CONFIG QUIET COMPONENTS rendering)
  if(Granit_FOUND OR TARGET granit::rendering OR
      NOT Granit_NOT_FOUND_MESSAGE MATCHES "材质布局包与当前 SDK 不匹配")
    message(FATAL_ERROR "未拒绝不兼容的布局包：${Granit_NOT_FOUND_MESSAGE}")
  endif()
  set_property(TARGET granit::material_layout PROPERTY GRANIT_LAYOUT_SIGNATURE "${signature}")
  find_package(Granit CONFIG REQUIRED COMPONENTS rendering)
elseif(ORDER STREQUAL "runtime")
  find_package(Granit CONFIG REQUIRED COMPONENTS rendering)
  find_package(GranitShaderTools CONFIG REQUIRED)
elseif(ORDER STREQUAL "tools")
  find_package(GranitShaderTools CONFIG REQUIRED)
  find_package(Granit CONFIG REQUIRED COMPONENTS rendering)
endif()
