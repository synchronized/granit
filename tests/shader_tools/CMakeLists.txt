# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  project(granit_shader_consumer LANGUAGES CXX)
  include(CTest)
  find_package(GranitShaderTools CONFIG REQUIRED)
  if(NOT GranitShaderTools_CAORS_BUILD_VERSION)
    message(FATAL_ERROR "GranitShaderTools 未记录 CaorsBuild 版本，请重新安装匹配的宿主 SDK")
  endif()
  find_package(CaorsBuild "${GranitShaderTools_CAORS_BUILD_VERSION}" EXACT CONFIG REQUIRED)
  include("../../cmake/dependencies/caors_build.cmake")
  granit_configure_build()
  include("../../cmake/dependencies/catalog.cmake")
  caors_detect_platform(PREFIX granit_platform)
  set(granit_caors_runtime caors_runtime::caors)
endif()
find_program(spirv_val spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
include("../../cmake/toolchain/granit_shader_toolchain.cmake")
granit_find_shader_toolchain()
if(NOT GRANIT_TINT_EXECUTABLE)
  message(FATAL_ERROR "宿主双目标验收需要 Tint，请设置 GRANIT_SHADER_TOOLCHAIN_ROOT")
endif()
if(NOT TARGET granit_shader_compiler)
  add_subdirectory("../../tools/shader_compiler" compiler)
endif()
add_executable(host_contract host.cpp)
target_link_libraries(host_contract PRIVATE granit::shader_tools)
caors_target_warnings(host_contract LEVEL STRICT WARNINGS_AS_ERRORS ON)
if(granit_platform_SYSTEM STREQUAL "Windows")
  add_custom_command(TARGET host_contract POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "$<TARGET_FILE:slang::slang>" "$<TARGET_FILE_DIR:host_contract>")
  get_target_property(runtime ${granit_caors_runtime} TYPE)
  if(runtime STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET host_contract POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:${granit_caors_runtime}>" "$<TARGET_FILE_DIR:host_contract>")
  endif()
endif()
# 宿主编译器和目标 SDK 可来自不同平台，只传标准 Slang 根目录，不链接目标库。
set(GRANIT_TEST_STANDARD_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../include" CACHE PATH
  "待验收的标准着色器 include 目录")
if(NOT EXISTS "${GRANIT_TEST_STANDARD_INCLUDE_DIR}/granit/standard/slang/surface.slangh")
  message(FATAL_ERROR "标准着色器目录无效：${GRANIT_TEST_STANDARD_INCLUDE_DIR}")
endif()
add_test(NAME granit.shader.host COMMAND host_contract "${CMAKE_CURRENT_SOURCE_DIR}"
  "${GRANIT_TEST_STANDARD_INCLUDE_DIR}")
add_test(NAME granit.shader.program COMMAND host_contract --program
  "${spirv_val}" "${GRANIT_TINT_EXECUTABLE}")
add_test(NAME granit.shader.cache COMMAND host_contract --cache
  "${spirv_val}" "${GRANIT_TINT_EXECUTABLE}")
set(portable_command "${Python3_EXECUTABLE}"
  "${CMAKE_CURRENT_SOURCE_DIR}/portable.py" "$<TARGET_FILE:host_contract>"
  "${GRANIT_TINT_EXECUTABLE}" "${spirv_val}" "${GRANIT_VALIDATE_SCRIPT}"
  "${GRANIT_TEST_STANDARD_INCLUDE_DIR}" "$<TARGET_FILE:granit_shader_compiler>")
# 有 SPIRV-Tools 时额外验证优化路径，基准归档始终使用默认策略。
find_program(spirv_opt spirv-opt HINTS "$ENV{VULKAN_SDK}/Bin")
set(optimization_test_args)
if(spirv_opt)
  set(optimization_test_args --spirv-opt "${spirv_opt}")
endif()
add_test(NAME granit.shader.portable COMMAND ${portable_command} ${optimization_test_args})
add_custom_target(granit_test_assets
  COMMAND ${portable_command} --output-dir "${CMAKE_CURRENT_BINARY_DIR}/assets"
  DEPENDS host_contract granit_shader_compiler VERBATIM)
set_tests_properties(granit.shader.host granit.shader.program granit.shader.cache
  granit.shader.portable PROPERTIES LABELS "integration;shader_tools" TIMEOUT 180)
