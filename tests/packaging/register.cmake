# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 使用根工程的工具链和配置验证安装包及父工程。
option(GRANIT_GPU_TEST_LIVE "运行真实 Vulkan 设备消费者" OFF)
if(backend STREQUAL "VULKAN")
  option(GRANIT_GPU_TEST_RETIREMENT_TRACE "记录 Vulkan 交换链退休的实际同步结果" OFF)
  if(GRANIT_GPU_TEST_RETIREMENT_TRACE)
    target_compile_definitions(granit_gpu PRIVATE GRANIT_GPU_TEST_RETIREMENT_TRACE)
  endif()
endif()
set(GRANIT_GPU_TEST_SDL3_DIR "" CACHE PATH "额外验证 Win32 SDL3 宿主的 SDL3Config.cmake 目录")
if(GRANIT_GPU_TEST_SDL3_DIR
    AND NOT (granit_platform_SYSTEM STREQUAL "Windows" AND GRANIT_GPU_TEST_LIVE))
  message(FATAL_ERROR "SDL3 窗口测试需要 Windows 和 GRANIT_GPU_TEST_LIVE=ON")
endif()
option(GRANIT_GPU_TEST_IMGUI "构建 ImGui 渲染适配器消费者" OFF)
if(GRANIT_GPU_TEST_IMGUI)
  add_subdirectory(packaging/imgui)
endif()
add_test(NAME granit.dependencies.host COMMAND "${CMAKE_COMMAND}"
  -S "${root}/tests/packaging/ui_dependencies" -B "${CMAKE_CURRENT_BINARY_DIR}/ui-host")
get_property(modules GLOBAL PROPERTY CAORS_BUILD_MODULE_DIR)
set(archive_test_dir "${CMAKE_CURRENT_BINARY_DIR}/core-archives")
file(MAKE_DIRECTORY "${archive_test_dir}")
add_test(NAME granit.dependencies.archives COMMAND "${CMAKE_COMMAND}"
  "-Dmodules=${modules}" -P "${root}/tests/packaging/check_core_archives.cmake"
  WORKING_DIRECTORY "${archive_test_dir}")
set_tests_properties(granit.dependencies.archives PROPERTIES LABELS packaging)
include("${root}/tests/packaging/sdk_build.cmake")
add_test(NAME granit.gpu.packaging COMMAND "${CMAKE_COMMAND}"
  "-Dhost_tools=${GRANIT_BUILD_SHADER_TOOLS}" "-Dslang_root=${GRANIT_SLANG_ROOT}"
  "-Dcache_root=${granit_cache_root}" "-Ddatadir=${CMAKE_INSTALL_DATADIR}"
  "-Dsdl3=${GRANIT_GPU_TEST_SDL3_DIR}"
  "-Dlive=${GRANIT_GPU_TEST_LIVE}" "-Dbinary=${CMAKE_BINARY_DIR}" "-Dsource=${CMAKE_SOURCE_DIR}"
  "-Dgenerator=${CMAKE_GENERATOR}" "-Dplatform=${CMAKE_GENERATOR_PLATFORM}"
  "-Dtoolset=${CMAKE_GENERATOR_TOOLSET}" "-Dcompiler=${CMAKE_CXX_COMPILER}"
  "-Dtoolchain=${CMAKE_TOOLCHAIN_FILE}" "-Dconfig=$<CONFIG>"
  "-Dshared=$<STREQUAL:${linkage},SHARED>" "-Dlibdir=${CMAKE_INSTALL_LIBDIR}"
  "-Druntime_dir=${caors_DIR}" "-Dexpected_version=${granit_caors_version}"
  "-Dmodules=${modules}" "-Dsdk_binary=${granit_caors_binary}" "-Dbackend=${backend}"
  -P "${root}/tests/packaging/check_gpu_core.cmake")
set_tests_properties(granit.dependencies.host granit.gpu.packaging PROPERTIES LABELS packaging)
if(GRANIT_GPU_TEST_LIVE AND NOT granit_platform_SYSTEM STREQUAL "Emscripten")
  # 压力只依赖已安装的消费者。单独选择 stress 时 CTest 先准备这次的安装树。
  set_tests_properties(granit.gpu.packaging PROPERTIES FIXTURES_SETUP installed_gpu)
  add_test(NAME granit.gpu.stress COMMAND "${CMAKE_CTEST_COMMAND}"
    --test-dir "${CMAKE_BINARY_DIR}/consumer-check/isolated" -C "$<CONFIG>"
    -R "^gpu[.]lifecycle[.]stress$" --no-tests=error --output-on-failure)
  set_tests_properties(granit.gpu.stress PROPERTIES FIXTURES_REQUIRED installed_gpu
    LABELS "stress;gpu;backend" TIMEOUT 200 RUN_SERIAL TRUE)
endif()
