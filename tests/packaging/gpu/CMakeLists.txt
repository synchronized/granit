# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_gpu_consumer LANGUAGES CXX)

if(DEFINED GPU_SOURCE)
  set(host_compiler "${CMAKE_CXX_COMPILER}")
  set(host_flags "${CMAKE_CXX_FLAGS}")
  set(host_shared "${BUILD_SHARED_LIBS}")
  set(host_prefix "${CMAKE_PREFIX_PATH}")
  add_subdirectory("${GPU_SOURCE}" gpu)
  if(NOT "${CMAKE_CXX_COMPILER}" STREQUAL host_compiler OR
      NOT "${CMAKE_CXX_FLAGS}" STREQUAL host_flags OR
      NOT "${BUILD_SHARED_LIBS}" STREQUAL host_shared OR
      NOT "${CMAKE_PREFIX_PATH}" STREQUAL host_prefix)
    message(FATAL_ERROR "GPU 子项目改变了父工程配置")
  endif()
else()
  find_package(GranitGPU CONFIG REQUIRED)
endif()

foreach(dep IN ITEMS caors::caors caors::jobs caors::async SDL3::SDL3 granit::granit)
  if(TARGET "${dep}")
    message(FATAL_ERROR "GPU Core 意外创建依赖：${dep}")
  endif()
endforeach()
foreach(prop IN ITEMS INTERFACE_COMPILE_OPTIONS INTERFACE_LINK_LIBRARIES
    INTERFACE_INCLUDE_DIRECTORIES INTERFACE_COMPILE_DEFINITIONS)
  get_target_property(value granit::gpu "${prop}")
  if(value MATCHES "Vulkan-Headers|SDL3|caors::|Werror|/WX|use-port|/3rd/")
    message(FATAL_ERROR "GPU Core 泄漏了 ${prop}：${value}")
  endif()
endforeach()

add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE granit::gpu)
get_target_property(kind granit::gpu TYPE)
if(BUILD_SHARED_LIBS)
  if(NOT kind STREQUAL "SHARED_LIBRARY")
    message(FATAL_ERROR "未生成共享库")
  endif()
  if(WIN32)
    add_custom_command(TARGET consumer POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
      copy_if_different "$<TARGET_FILE:granit::gpu>" "$<TARGET_FILE_DIR:consumer>")
  endif()
elseif(NOT kind STREQUAL "STATIC_LIBRARY")
  message(FATAL_ERROR "未生成静态库")
endif()

enable_testing()
add_test(NAME gpu.consumer COMMAND consumer)
