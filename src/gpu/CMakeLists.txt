# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_gpu LANGUAGES CXX)

# 仅加载构建模块，不配置上游项目和运行库。
set(granit_caors_build_version "0.13.0")
if(DEFINED GRANIT_CAORS_SOURCE_DIR)
  get_filename_component(GRANIT_CAORS_SOURCE_DIR "${GRANIT_CAORS_SOURCE_DIR}" ABSOLUTE)
  set(modules "${GRANIT_CAORS_SOURCE_DIR}/cmake")
  if(NOT EXISTS "${modules}/CaorsBuild.cmake")
    message(FATAL_ERROR "GRANIT_CAORS_SOURCE_DIR 缺少 cmake/CaorsBuild.cmake")
  endif()
  include("${modules}/caors_version.cmake")
  if(NOT CAORS_PROJECT_VERSION STREQUAL granit_caors_build_version)
    message(FATAL_ERROR "需要 CaorsBuild ${granit_caors_build_version}，实际为 ${CAORS_PROJECT_VERSION}")
  endif()
  include("${modules}/CaorsBuild.cmake")
else()
  find_package(CaorsBuild ${granit_caors_build_version} EXACT CONFIG REQUIRED)
endif()

caors_detect_platform(PREFIX gpu_target)
if(gpu_target_SYSTEM STREQUAL "Emscripten")
  set(backend WEBGPU)
elseif(gpu_target_SYSTEM MATCHES "^(Windows|Linux)$")
  set(backend VULKAN)
else()
  message(FATAL_ERROR "GPU Core 暂不支持目标平台 ${gpu_target_SYSTEM}")
endif()
if(DEFINED GRANIT_GPU_BACKEND AND NOT GRANIT_GPU_BACKEND STREQUAL "AUTO"
    AND NOT GRANIT_GPU_BACKEND STREQUAL backend)
  message(FATAL_ERROR
    "GRANIT_GPU_BACKEND=${GRANIT_GPU_BACKEND} 与 ${gpu_target_SYSTEM} 不匹配，需要 ${backend}")
endif()
caors_resolve_linkage(OUT_VAR linkage REQUEST AUTO)
message(STATUS "Granit GPU: ${gpu_target_SYSTEM} / ${backend} / ${linkage}")

include(GNUInstallDirs)
include(GenerateExportHeader)
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(generated "${CMAKE_CURRENT_BINARY_DIR}/include")
add_library(granit_gpu ${linkage})
add_library(granit::gpu ALIAS granit_gpu)
set_target_properties(granit_gpu PROPERTIES EXPORT_NAME gpu CXX_VISIBILITY_PRESET hidden)
target_compile_features(granit_gpu PUBLIC cxx_std_20)
caors_target_warnings(granit_gpu LEVEL STRICT WARNINGS_AS_ERRORS ON)

generate_export_header(granit_gpu
  EXPORT_MACRO_NAME GRANIT_GPU_API
  EXPORT_FILE_NAME "${generated}/granit/gpu/export.h"
)
target_sources(granit_gpu PUBLIC FILE_SET HEADERS
  BASE_DIRS "${root}/include" "${generated}"
  FILES "${root}/include/granit/gpu/backend.h" "${generated}/granit/gpu/export.h"
)
if(backend STREQUAL "VULKAN")
  target_sources(granit_gpu PRIVATE vulkan.cpp)
  target_include_directories(granit_gpu PRIVATE "${root}/3rd/Vulkan-Headers-1.4.350/include")
else()
  target_sources(granit_gpu PRIVATE webgpu.cpp)
  include("${root}/cmake/granit_web.cmake")
  granit_target_webgpu(granit_gpu)
endif()

install(TARGETS granit_gpu EXPORT GranitGPU
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
  LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)
install(EXPORT GranitGPU NAMESPACE granit:: FILE GranitGPUConfig.cmake
  DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/GranitGPU"
)

if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
  if(BUILD_TESTING)
    if(DEFINED GRANIT_CAORS_SOURCE_DIR)
      set(caors "${GRANIT_CAORS_SOURCE_DIR}")
      set(source_mode ON)
    else()
      set(caors "${CaorsBuild_DIR}")
      set(source_mode OFF)
    endif()
    add_test(NAME granit.gpu.packaging COMMAND "${CMAKE_COMMAND}"
      "-Dbinary=${CMAKE_CURRENT_BINARY_DIR}" "-Dsource=${CMAKE_CURRENT_SOURCE_DIR}"
      "-Dgenerator=${CMAKE_GENERATOR}" "-Dplatform=${CMAKE_GENERATOR_PLATFORM}"
      "-Dtoolset=${CMAKE_GENERATOR_TOOLSET}" "-Dcompiler=${CMAKE_CXX_COMPILER}"
      "-Dtoolchain=${CMAKE_TOOLCHAIN_FILE}" "-Dconfig=$<CONFIG>"
      "-Dshared=$<STREQUAL:${linkage},SHARED>" "-Dlibdir=${CMAKE_INSTALL_LIBDIR}"
      "-Dcaors=${caors}" "-Dsource_mode=${source_mode}" "-Dbackend=${backend}"
      -P "${root}/tests/packaging/check_gpu_core.cmake")
  endif()
endif()
