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

# 上游会一次导入多个组件声明。只检查真实使用要求，不以目标存在推断已经链接。
foreach(dep IN ITEMS caors::caors caors::math SDL3::SDL3 granit::granit)
  if(TARGET "${dep}")
    message(FATAL_ERROR "GPU Core 意外创建依赖：${dep}")
  endif()
endforeach()
foreach(prop IN ITEMS INTERFACE_COMPILE_OPTIONS INTERFACE_LINK_LIBRARIES
    INTERFACE_INCLUDE_DIRECTORIES INTERFACE_COMPILE_DEFINITIONS)
  get_target_property(value granit::gpu "${prop}")
  if(prop STREQUAL "INTERFACE_LINK_LIBRARIES")
    if(NOT "caors::base" IN_LIST value)
      message(FATAL_ERROR "公开结果类型缺少 Caors Base 依赖")
    endif()
    list(REMOVE_ITEM value caors::base)
  endif()
  if(value MATCHES "Vulkan-Headers|SDL3|caors::|Werror|/WX|use-port|/3rd/")
    message(FATAL_ERROR "GPU Core 泄漏了 ${prop}：${value}")
  endif()
endforeach()

add_executable(lifecycle lifecycle.cpp)
target_link_libraries(lifecycle PRIVATE granit::gpu)
if(EMSCRIPTEN)
  configure_file(lifecycle.html lifecycle.html COPYONLY)
endif()
add_executable(consumer main.cpp)
target_link_libraries(consumer PRIVATE granit::gpu)
# 两个程序共用输出目录，由 consumer 统一复制所需 DLL。
add_dependencies(lifecycle consumer)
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
add_test(NAME gpu.lifecycle COMMAND lifecycle)
if(GPU_TEST_LIVE AND NOT EMSCRIPTEN)
  add_test(NAME gpu.lifecycle.live COMMAND lifecycle --live)
  add_test(NAME gpu.lifecycle.startup COMMAND lifecycle --live startup)
  set_tests_properties(gpu.lifecycle.live gpu.lifecycle.startup PROPERTIES TIMEOUT 45)
endif()

if(CHECK_MATH)
  find_package(caors ${EXPECTED_CAORS} EXACT CONFIG REQUIRED COMPONENTS math)
  add_executable(math_consumer math.cpp)
  target_link_libraries(math_consumer PRIVATE caors::math)
  target_compile_definitions(math_consumer PRIVATE EXPECTED_CAORS="${EXPECTED_CAORS}")
  add_test(NAME gpu.caors_math COMMAND math_consumer)
endif()

get_target_property(runtime_type caors_runtime::caors TYPE)
if(runtime_type STREQUAL "STATIC_LIBRARY")
  target_compile_definitions(consumer PRIVATE EXPECT_STATIC_CAORS)
endif()
if(WIN32 AND runtime_type STREQUAL "SHARED_LIBRARY")
  add_custom_command(TARGET consumer POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
    copy_if_different "$<TARGET_FILE:caors_runtime::caors>" "$<TARGET_FILE_DIR:consumer>")
endif()
