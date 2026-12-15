# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_gpu LANGUAGES CXX)

# 构建模块可来自源码或安装包，运行库由宿主显式提供。
include(caors_pin.cmake)
if(DEFINED GRANIT_CAORS_SOURCE_DIR)
  get_filename_component(GRANIT_CAORS_SOURCE_DIR "${GRANIT_CAORS_SOURCE_DIR}" ABSOLUTE)
  set(modules "${GRANIT_CAORS_SOURCE_DIR}/cmake")
  if(NOT EXISTS "${modules}/CaorsBuild.cmake")
    message(FATAL_ERROR "GRANIT_CAORS_SOURCE_DIR 缺少 cmake/CaorsBuild.cmake")
  endif()
  include("${modules}/caors_version.cmake")
  if(NOT CAORS_PROJECT_VERSION STREQUAL granit_caors_version)
    message(FATAL_ERROR "需要 CaorsBuild ${granit_caors_version}，实际为 ${CAORS_PROJECT_VERSION}")
  endif()
  include("${modules}/CaorsBuild.cmake")
else()
  find_package(CaorsBuild ${granit_caors_version} EXACT CONFIG REQUIRED)
endif()

caors_detect_platform(PREFIX gpu_target)
caors_detect_compiler(PREFIX gpu_cxx LANGUAGE CXX)
if(gpu_target_SYSTEM STREQUAL "Emscripten")
  set(backend WEBGPU)
  set(gpu_os web)
elseif(gpu_target_SYSTEM STREQUAL "Windows")
  set(backend VULKAN)
  set(gpu_os windows)
elseif(gpu_target_SYSTEM STREQUAL "Linux")
  set(gpu_os linux_os)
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
message(STATUS "Granit GPU: ${gpu_target_SYSTEM} / ${gpu_target_ARCH} / ${backend} / ${linkage}")
message(STATUS "Granit CXX: ${gpu_cxx_ID} ${gpu_cxx_VERSION} / ${gpu_cxx_FRONTEND_VARIANT}")

find_package(caors ${granit_caors_version} EXACT CONFIG REQUIRED COMPONENTS base core platform containers)
get_target_property(caors_linkage caors_runtime::caors TYPE)
if(linkage STREQUAL "SHARED" AND caors_linkage STREQUAL "STATIC_LIBRARY")
  message(FATAL_ERROR "共享 GPU Core 需要共享 Caors，避免创建多个运行库身份域")
endif()
message(STATUS "Granit Caors: ${caors_VERSION} / ${caors_linkage} / ${caors_DIR}")

include(GNUInstallDirs)
include(GenerateExportHeader)
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(generated "${CMAKE_CURRENT_BINARY_DIR}/include")
add_library(granit_gpu ${linkage} runtime.cpp device.cpp timeline.cpp bindings.cpp recording.cpp)
target_link_libraries(granit_gpu PUBLIC caors::base caors::core PRIVATE caors::platform caors::containers)
# 与 Caors C++ 探测独立核对。只传给库本身，不改动宿主工具链或下游定义。
target_compile_definitions(granit_gpu PRIVATE GRANIT_GPU_TARGET_OS=${gpu_os})
if(gpu_cxx_ID MATCHES "^(GNU|Clang|MSVC|AppleClang)$")
  set(compiler_GNU gcc)
  set(compiler_Clang clang)
  set(compiler_MSVC msvc)
  set(compiler_AppleClang apple_clang)
  target_compile_definitions(granit_gpu PRIVATE GRANIT_GPU_FRONTEND=${compiler_${gpu_cxx_ID}})
endif()
target_compile_definitions(granit_gpu PRIVATE GRANIT_CAORS_VERSION="${granit_caors_version}")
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
  FILES "${root}/include/granit/integrations/sdl3/gpu_surface.h"
    "${root}/include/granit/gpu/surface_source.h"
    "${root}/include/granit/gpu/device.h" "${root}/include/granit/gpu/backend.h" "${generated}/granit/gpu/export.h"
)
if(backend STREQUAL "VULKAN")
  # 仅检查目标模块的入口和资源，不引入宿主编译工具链。
  enable_language(C)
  set(reflect_dir "${root}/3rd/spirv-reflect-1.4.350.0")
  set(spirv_dir "${root}/3rd/spirv-headers-1.4.350.0")
  add_library(granit_gpu_reflect OBJECT "${reflect_dir}/spirv_reflect.c")
  set_target_properties(granit_gpu_reflect PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
  foreach(target IN ITEMS granit_gpu_reflect granit_gpu)
    target_compile_definitions(${target} PRIVATE SPIRV_REFLECT_USE_SYSTEM_SPIRV_H)
    target_include_directories(${target} SYSTEM PRIVATE "${reflect_dir}" "${spirv_dir}/include")
  endforeach()
  target_sources(granit_gpu PRIVATE vulkan.cpp $<TARGET_OBJECTS:granit_gpu_reflect>)
  install(FILES "${reflect_dir}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/GranitGPU/spirv-reflect")
  install(FILES "${spirv_dir}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/GranitGPU/spirv-headers")
  target_include_directories(granit_gpu SYSTEM PRIVATE "${root}/3rd/volk-1.4.350")
  find_package(Threads REQUIRED)
  target_link_libraries(granit_gpu PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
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
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/GranitGPU")
configure_file(GranitGPUConfig.cmake.in GranitGPUConfig.cmake @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/GranitGPUConfig.cmake" DESTINATION "${package_dir}")
install(EXPORT GranitGPU NAMESPACE granit:: FILE GranitGPUTargets.cmake DESTINATION "${package_dir}")

if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
  if(BUILD_TESTING)
    option(GRANIT_GPU_TEST_LIVE "运行真实 Vulkan 设备消费者" OFF)
    set(GRANIT_GPU_TEST_SDL3_DIR "" CACHE PATH "额外验证 Win32 SDL3 宿主的 SDL3Config.cmake 目录")
    if(GRANIT_GPU_TEST_SDL3_DIR AND NOT (gpu_target_SYSTEM STREQUAL "Windows" AND GRANIT_GPU_TEST_LIVE))
      message(FATAL_ERROR "SDL3 窗口测试需要 Windows 和 GRANIT_GPU_TEST_LIVE=ON")
    endif()
    add_subdirectory("${root}/tests/gpu" contract-tests)
    if(DEFINED GRANIT_CAORS_SOURCE_DIR)
      set(caors "${GRANIT_CAORS_SOURCE_DIR}")
      set(source_mode ON)
    else()
      set(caors "${CaorsBuild_DIR}")
      set(source_mode OFF)
    endif()
    add_test(NAME granit.gpu.packaging COMMAND "${CMAKE_COMMAND}"
      "-Dsdl3=${GRANIT_GPU_TEST_SDL3_DIR}"
      "-Dlive=${GRANIT_GPU_TEST_LIVE}" "-Dbinary=${CMAKE_CURRENT_BINARY_DIR}" "-Dsource=${CMAKE_CURRENT_SOURCE_DIR}"
      "-Dgenerator=${CMAKE_GENERATOR}" "-Dplatform=${CMAKE_GENERATOR_PLATFORM}"
      "-Dtoolset=${CMAKE_GENERATOR_TOOLSET}" "-Dcompiler=${CMAKE_CXX_COMPILER}"
      "-Dtoolchain=${CMAKE_TOOLCHAIN_FILE}" "-Dconfig=$<CONFIG>"
      "-Dshared=$<STREQUAL:${linkage},SHARED>" "-Dlibdir=${CMAKE_INSTALL_LIBDIR}"
      "-Druntime_dir=${caors_DIR}" "-Dexpected_version=${granit_caors_version}"
      "-Dcaors=${caors}" "-Dsource_mode=${source_mode}" "-Dbackend=${backend}"
      -P "${root}/tests/packaging/check_gpu_core.cmake")
  endif()
endif()
