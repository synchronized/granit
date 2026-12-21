# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_shader_program LANGUAGES CXX)
if(NOT TARGET granit::shader_tools)
  find_package(CaorsBuild CONFIG REQUIRED)
  find_package(GranitShaderTools CONFIG REQUIRED)
endif()
add_executable(granit_shader_program main.cpp)
target_link_libraries(granit_shader_program PRIVATE granit::shader_tools)
caors_target_warnings(granit_shader_program LEVEL STRICT WARNINGS_AS_ERRORS ON)
caors_detect_platform(PREFIX granit_platform)
if(granit_platform_SYSTEM STREQUAL "Windows")
  add_custom_command(TARGET granit_shader_program POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
    copy_if_different "$<TARGET_FILE:slang::slang>" "$<TARGET_FILE_DIR:granit_shader_program>")
  set(runtime caors::caors)
  if(TARGET caors_runtime::caors)
    set(runtime caors_runtime::caors)
  endif()
  get_target_property(linkage ${runtime} TYPE)
  if(linkage STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET granit_shader_program POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
      copy_if_different "$<TARGET_FILE:${runtime}>" "$<TARGET_FILE_DIR:granit_shader_program>")
  endif()
endif()

if(BUILD_TESTING)
  enable_testing()
  include(tests/checks.cmake)
endif()
