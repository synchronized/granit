# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_gpu LANGUAGES CXX)

if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
endif()
include("../../cmake/dependencies/granit.cmake")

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

if(linkage STREQUAL "SHARED" AND caors_linkage STREQUAL "STATIC_LIBRARY")
  message(FATAL_ERROR "共享 GPU Core 需要共享 Caors，避免创建多个运行库身份域")
endif()

include(GNUInstallDirs)
include(GenerateExportHeader)
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(generated "${CMAKE_CURRENT_BINARY_DIR}/include")
option(GRANIT_ENABLE_GPU_DEBUG_LABELS "原生调试标记与对象名称" ON)
option(GRANIT_ENABLE_GPU_PROFILING "按需采集 GPU 时间戳" ON)
configure_file(options.h.in "${generated}/granit/gpu/options.h")
set(gpu_common_sources
  "${CMAKE_CURRENT_SOURCE_DIR}/core/device.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/diagnostics/fault.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/command/timeline.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/bindings.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/shader_library.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/pipeline/decode.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/command/recording.cpp"
)
add_library(granit_gpu ${linkage} core/runtime.cpp ${gpu_common_sources})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND linkage STREQUAL "SHARED")
  # 主程序的 RUNPATH 不传递给间接依赖。部署时从本库所在目录查找 Caors。
  set_property(TARGET granit_gpu APPEND PROPERTY INSTALL_RPATH "$ORIGIN")
endif()
target_include_directories(granit_gpu PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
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
# 仅启用采集的构建引入 CPU 客户端。静态图实现也要解析同一客户端。
set(granit_cpu_trace OFF)
if(NOT backend STREQUAL "WEBGPU" AND TARGET caors::profiling)
  get_target_property(profile_defs caors::profiling INTERFACE_COMPILE_DEFINITIONS)
  if("CAORS_PROFILE_TRACY" IN_LIST profile_defs)
    if(linkage STREQUAL "SHARED")
      get_target_property(client_type Tracy::TracyClient TYPE)
      if(NOT client_type STREQUAL "SHARED_LIBRARY")
        message(FATAL_ERROR "共享 Granit 与宿主需共用 Tracy Client，请配置 TRACY_STATIC=OFF")
      endif()
    endif()
    set(granit_cpu_trace ON)
    target_link_libraries(granit_gpu PRIVATE caors::profiling)
  endif()
endif()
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
  FILES "${generated}/granit/gpu/options.h"
    "${root}/include/granit/integrations/caors/gpu_async.h"
    "${root}/include/granit/integrations/sdl3/gpu_surface.h"
    "${root}/include/granit/gpu/surface_source.h"
    "${root}/include/granit/gpu/shader_library.h"
    "${root}/include/granit/gpu/device.h" "${root}/include/granit/gpu/backend.h" "${generated}/granit/gpu/export.h"
)
if(backend STREQUAL "VULKAN")
  include(backends/vulkan/backend.cmake)
else()
  include(backends/webgpu/backend.cmake)
endif()

install(FILES "${root}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/GranitGPU")
install(TARGETS granit_gpu EXPORT GranitGPU
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
  LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  FILE_SET HEADERS DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)
add_subdirectory("../render_graph" render_graph)
add_subdirectory("../rendering" rendering)
add_subdirectory("../standard" standard)
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/GranitGPU")
include("${root}/cmake/granit_imgui.cmake")
install(FILES "${root}/cmake/granit_imgui.cmake" DESTINATION "${package_dir}")
configure_file(GranitGPUConfig.cmake.in GranitGPUConfig.cmake @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/GranitGPUConfig.cmake" DESTINATION "${package_dir}")
install(EXPORT GranitStandard NAMESPACE granit:: FILE GranitStandardTargets.cmake DESTINATION "${package_dir}")
install(EXPORT GranitRendering NAMESPACE granit:: FILE GranitRenderingTargets.cmake DESTINATION "${package_dir}")
install(EXPORT GranitGPU NAMESPACE granit:: FILE GranitGPUTargets.cmake DESTINATION "${package_dir}")

if(PROJECT_IS_TOP_LEVEL OR granit_root_top_level)
  include(CTest)
  set(granit_entry "${CMAKE_SOURCE_DIR}")
  if(BUILD_TESTING)
    option(GRANIT_GPU_TEST_LIVE "运行真实 Vulkan 设备消费者" OFF)
    if(backend STREQUAL "VULKAN")
      option(GRANIT_GPU_TEST_RETIREMENT_TRACE "记录 Vulkan 交换链退休的实际同步结果" OFF)
      if(GRANIT_GPU_TEST_RETIREMENT_TRACE)
        target_compile_definitions(granit_gpu PRIVATE GRANIT_GPU_TEST_RETIREMENT_TRACE)
      endif()
    endif()
    set(GRANIT_GPU_TEST_SDL3_DIR "" CACHE PATH "额外验证 Win32 SDL3 宿主的 SDL3Config.cmake 目录")
    if(GRANIT_GPU_TEST_SDL3_DIR AND NOT (gpu_target_SYSTEM STREQUAL "Windows" AND GRANIT_GPU_TEST_LIVE))
      message(FATAL_ERROR "SDL3 窗口测试需要 Windows 和 GRANIT_GPU_TEST_LIVE=ON")
    endif()
    add_subdirectory("${root}/tests" contract-tests)
    option(GRANIT_GPU_TEST_IMGUI "构建 ImGui 渲染适配器消费者" OFF)
    if(GRANIT_GPU_TEST_IMGUI)
      add_subdirectory("${root}/tests/packaging/imgui" imgui-tests)
    endif()
    add_test(NAME granit.dependencies.host COMMAND "${CMAKE_COMMAND}"
      -S "${root}/tests/packaging/ui_dependencies" -B "${CMAKE_CURRENT_BINARY_DIR}/ui-host")
    get_property(modules GLOBAL PROPERTY CAORS_BUILD_MODULE_DIR)
    include("${root}/tests/packaging/sdk_build.cmake")
    add_test(NAME granit.gpu.packaging COMMAND "${CMAKE_COMMAND}"
      "-Dcache_root=${granit_cache_root}" "-Ddatadir=${CMAKE_INSTALL_DATADIR}"
      "-Dsdl3=${GRANIT_GPU_TEST_SDL3_DIR}"
      "-Dlive=${GRANIT_GPU_TEST_LIVE}" "-Dbinary=${CMAKE_BINARY_DIR}" "-Dsource=${granit_entry}"
      "-Dgenerator=${CMAKE_GENERATOR}" "-Dplatform=${CMAKE_GENERATOR_PLATFORM}"
      "-Dtoolset=${CMAKE_GENERATOR_TOOLSET}" "-Dcompiler=${CMAKE_CXX_COMPILER}"
      "-Dtoolchain=${CMAKE_TOOLCHAIN_FILE}" "-Dconfig=$<CONFIG>"
      "-Dshared=$<STREQUAL:${linkage},SHARED>" "-Dlibdir=${CMAKE_INSTALL_LIBDIR}"
      "-Druntime_dir=${caors_DIR}" "-Dexpected_version=${granit_caors_version}"
      "-Dmodules=${modules}" "-Dsdk_binary=${granit_caors_binary}" "-Dbackend=${backend}"
      -P "${root}/tests/packaging/check_gpu_core.cmake")
    set_tests_properties(granit.dependencies.host granit.gpu.packaging PROPERTIES LABELS packaging)
    if(GRANIT_GPU_TEST_LIVE AND NOT EMSCRIPTEN)
      # 压力只依赖已安装的消费者。单独选择 stress 时 CTest 先准备这次的安装树。
      set_tests_properties(granit.gpu.packaging PROPERTIES FIXTURES_SETUP installed_gpu)
      add_test(NAME granit.gpu.stress COMMAND "${CMAKE_CTEST_COMMAND}"
        --test-dir "${CMAKE_BINARY_DIR}/consumer-check/isolated" -C "$<CONFIG>"
        -R "^gpu[.]lifecycle[.]stress$" --no-tests=error --output-on-failure)
      set_tests_properties(granit.gpu.stress PROPERTIES FIXTURES_REQUIRED installed_gpu
        LABELS "stress;gpu;backend" TIMEOUT 200 RUN_SERIAL TRUE)
    endif()
  endif()
endif()
