# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

include_guard(DIRECTORY)
include("${CMAKE_CURRENT_LIST_DIR}/caors_build.cmake")
set(granit_defaults "")
set(granit_core_range "")
set(granit_catch_range "")
if(NOT PROJECT_IS_TOP_LEVEL)
  set(granit_defaults DEFAULTS)
  # 父工程可选择同一小版本内的补丁，声明与已有目标使用相同边界。
  string(REPLACE "." ";" parts "${granit_caors_version}")
  list(GET parts 0 major)
  list(GET parts 1 minor)
  math(EXPR next_minor "${minor} + 1")
  set(granit_core_limit "${major}.${next_minor}.0")
  set(granit_core_range VERSION_RANGE "${granit_caors_version}...<${granit_core_limit}")
  set(granit_catch_range VERSION_RANGE "3.15.0...<4.0")
endif()
granit_configure_build()
caors_detect_platform(PREFIX granit_platform)
# 在引入源码依赖前统一桌面运行目录，保留父工程和多配置生成器的布局。
if(PROJECT_IS_TOP_LEVEL AND NOT granit_platform_SYSTEM STREQUAL "Emscripten"
    AND NOT DEFINED CMAKE_RUNTIME_OUTPUT_DIRECTORY)
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/catalog.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/spirv.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/integrations.cmake")

set(granit_components base identity containers)
if(GRANIT_BUILD_RUNTIME)
  list(APPEND granit_components core platform math diagnostics)
endif()

function(granit_use_caors_component target scope component)
  target_link_libraries(${target} ${scope} caors::${component})
  # 源码依赖与安装包一样按外部头处理，Granit 源码仍启用严格警告。
  target_include_directories(${target} SYSTEM PRIVATE
    "$<TARGET_PROPERTY:caors::${component},INTERFACE_INCLUDE_DIRECTORIES>")
endfunction()

# 子工程没有宿主目标时使用父工程声明的来源，避免本机安装包抢先覆盖。
if(NOT TARGET caors::caors AND NOT GRANIT_CAORS_SOURCE_DIR)
  if(caors_DIR OR TARGET caors_runtime::caors)
    find_package(caors CONFIG REQUIRED COMPONENTS ${granit_components})
  elseif(PROJECT_IS_TOP_LEVEL)
    find_package(caors ${granit_caors_version} EXACT CONFIG QUIET COMPONENTS ${granit_components})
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
    granit_declare_caors(${granit_defaults} ${granit_core_range})
    caors_resolve_dependency(caors PREFIX granit_selected)
    caors_add_dependency(caors OPTIONS
      CAORS_BUILD_TESTING OFF CAORS_BUILD_EXAMPLES OFF CAORS_BUILD_BENCHMARKS OFF)
  endif()
endif()

if(TARGET caors_runtime::caors)
  set(granit_caors_runtime caors_runtime::caors)
  set(granit_runtime_version "${caors_VERSION}")
else()
  set(granit_caors_runtime caors::caors)
  get_target_property(granit_runtime_version caors::caors VERSION)
endif()
if(DEFINED granit_selected_VERSION)
  set(granit_caors_version "${granit_selected_VERSION}")
elseif(NOT PROJECT_IS_TOP_LEVEL AND granit_runtime_version MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$"
    AND granit_runtime_version VERSION_GREATER_EQUAL granit_caors_version
    AND granit_runtime_version VERSION_LESS granit_core_limit)
  set(granit_caors_version "${granit_runtime_version}")
endif()
if(NOT granit_runtime_version STREQUAL granit_caors_version)
  message(FATAL_ERROR "需要 Caors ${granit_caors_version}，实际为 ${granit_runtime_version}")
endif()
foreach(component IN LISTS granit_components)
  if(NOT TARGET caors::${component})
    message(FATAL_ERROR "宿主 Caors 缺少组件 caors::${component}")
  endif()
endforeach()
get_target_property(caors_linkage ${granit_caors_runtime} TYPE)
message(STATUS "Granit Caors: ${granit_caors_version} / ${caors_linkage} / ${granit_caors_runtime}")

# 内嵌同一段校验代码，两个安装包均不依赖构建工具或彼此的安装位置。
configure_file("${CMAKE_CURRENT_LIST_DIR}/caors_consumer.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/granit_caors_consumer.cmake" @ONLY)
file(READ "${CMAKE_CURRENT_BINARY_DIR}/granit_caors_consumer.cmake" granit_caors_consumer)
