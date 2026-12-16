# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

include_guard(DIRECTORY)
include("${CMAKE_CURRENT_LIST_DIR}/caors_build.cmake")
set(granit_defaults DEFAULTS)
if(PROJECT_IS_TOP_LEVEL)
  set(granit_defaults "")
endif()
granit_configure_build()

# 仅最外层锁定全局来源。作为子工程时只提供目录默认值。
include("${CMAKE_CURRENT_LIST_DIR}/../../src/gpu/caors_pin.cmake")
caors_declare_dependency(Catch2 ${granit_defaults} VERSION 3.15.0
  URL "https://codeload.github.com/catchorg/Catch2/tar.gz/6ee0826dcae55ed1e06b2c5701981221e979e1e6"
  SHA256 1a89a8a42d387f8cd319b0c3ba94d9da02ce129c0e4f1b0b0aa35310f5397403)
caors_declare_dependency(glm ${granit_defaults} VERSION 1.0.3
  URL "https://codeload.github.com/g-truc/glm/tar.gz/8d1fd52e5ab5590e2c81768ace50c72bae28f2ed"
  SHA256 36eefbae41503e6822e8d9e1b4cc85c6a6621f17676f6258aaf0a64c2de0a09c)

if(PROJECT_NAME STREQUAL "granit_shader_tools")
  set(granit_components base)
else()
  set(granit_components base core platform containers math)
  if(PROJECT_IS_TOP_LEVEL AND BUILD_TESTING)
    list(APPEND granit_components diagnostics)
  endif()
endif()

if(NOT TARGET caors::caors AND NOT GRANIT_CAORS_SOURCE_DIR)
  if(caors_DIR OR TARGET caors_runtime::caors)
    find_package(caors CONFIG REQUIRED COMPONENTS ${granit_components})
  else()
    find_package(caors 0.15.0 EXACT CONFIG QUIET COMPONENTS ${granit_components})
    if(NOT caors_FOUND)
      find_package(caors 0.14.0 EXACT CONFIG QUIET COMPONENTS ${granit_components})
    endif()
  endif()
endif()

if(NOT TARGET caors::caors AND NOT TARGET caors_runtime::caors)
  set(granit_caors_binary "${CMAKE_CURRENT_BINARY_DIR}/_deps/caors-build")
  if(GRANIT_CAORS_SOURCE_DIR)
    get_filename_component(granit_core "${GRANIT_CAORS_SOURCE_DIR}" ABSOLUTE)
    if(NOT EXISTS "${granit_core}/cmake/caors_version.cmake")
      message(FATAL_ERROR "GRANIT_CAORS_SOURCE_DIR 缺少 Caors 版本文件")
    endif()
    include("${granit_core}/cmake/caors_version.cmake")
    if(NOT CAORS_PROJECT_VERSION STREQUAL granit_caors_version)
      message(FATAL_ERROR "需要 Caors ${granit_caors_version} 源码")
    endif()
    add_subdirectory("${granit_core}" "${granit_caors_binary}" EXCLUDE_FROM_ALL)
  else()
    caors_declare_dependency(caors ${granit_defaults} VERSION ${granit_caors_version}
      URL "${granit_caors_url}"
      SHA256 "${granit_caors_sha256}")
    caors_add_dependency(caors OPTIONS
      CAORS_BUILD_TESTING OFF CAORS_BUILD_EXAMPLES OFF CAORS_BUILD_BENCHMARKS OFF)
  endif()
endif()

if(TARGET caors_runtime::caors)
  set(granit_caors_runtime caors_runtime::caors)
  set(granit_caors_version "${caors_VERSION}")
else()
  set(granit_caors_runtime caors::caors)
  get_target_property(granit_caors_version caors::caors VERSION)
endif()
if(NOT granit_caors_version MATCHES "^0[.]1[45][.]0$")
  message(FATAL_ERROR "需要 Caors 0.14.0 或 0.15.0，实际为 ${granit_caors_version}")
endif()
foreach(component IN LISTS granit_components)
  if(NOT TARGET caors::${component})
    message(FATAL_ERROR "宿主 Caors 缺少组件 caors::${component}")
  endif()
endforeach()
get_target_property(caors_linkage ${granit_caors_runtime} TYPE)
message(STATUS "Granit Caors: ${granit_caors_version} / ${caors_linkage} / ${granit_caors_runtime}")
