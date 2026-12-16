# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(granit_shader_consumer LANGUAGES CXX)
  include(CTest)
  find_package(CaorsBuild 0.1.0 EXACT CONFIG REQUIRED)
  set(granit_caors_runtime caors_runtime::caors)
  find_package(GranitShaderTools CONFIG REQUIRED)
  find_program(GRANIT_TINT_EXECUTABLE tint HINTS "${GRANIT_SHADER_TOOLCHAIN_ROOT}/bin" REQUIRED)
endif()
find_program(spirv_val spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
if(NOT GRANIT_TINT_EXECUTABLE)
  message(FATAL_ERROR "双目标验收需要 Tint")
endif()
add_executable(host_contract host.cpp)
target_link_libraries(host_contract PRIVATE granit::shader_tools)
caors_target_warnings(host_contract LEVEL STRICT WARNINGS_AS_ERRORS ON)
if(WIN32)
  add_custom_command(TARGET host_contract POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${GRANIT_SHADER_TOOLCHAIN_ROOT}/bin/dxcompiler.dll" "$<TARGET_FILE_DIR:host_contract>")
  get_target_property(runtime ${granit_caors_runtime} TYPE)
  if(runtime STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET host_contract POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:${granit_caors_runtime}>" "$<TARGET_FILE_DIR:host_contract>")
  endif()
endif()
add_test(NAME granit.shader.host COMMAND host_contract "${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME granit.shader.portable COMMAND "${Python3_EXECUTABLE}"
  "${CMAKE_CURRENT_SOURCE_DIR}/portable.py" "$<TARGET_FILE:host_contract>"
  "${GRANIT_TINT_EXECUTABLE}" "${spirv_val}" "${GRANIT_TRANSLATE_SCRIPT}")
