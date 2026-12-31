# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

if(GRANIT_BUILD_SHADER_TOOLS)
  set(GRANIT_VALIDATE_SCRIPT "${root}/src/shader_tools/validate.py")
  add_subdirectory(shader_tools)
endif()
if(NOT GRANIT_BUILD_RUNTIME)
  return()
endif()

include(packaging/register.cmake)
if(NOT CMAKE_CROSSCOMPILING AND TARGET caors::profiling)
  add_executable(granit_profile_benchmark EXCLUDE_FROM_ALL "${root}/benchmarks/profiling/benchmark.cpp")
  target_link_libraries(granit_profile_benchmark PRIVATE granit::gpu caors::profiling)
  caors_target_warnings(granit_profile_benchmark LEVEL STRICT WARNINGS_AS_ERRORS ON)
endif()

# 用户关闭 BUILD_TESTING 时不会加载或下载任何测试依赖。
include("${root}/cmake/dependencies/catch2.cmake")
granit_prepare_gpu_catch2()

# Mock 替换设备实现，使用各层生产目标的源码清单，避免链接真实设备或重复维护清单。
get_target_property(gpu_common_sources granit_gpu GRANIT_COMMON_SOURCES)
get_target_property(gpu_binary granit_gpu BINARY_DIR)
set(generated "${gpu_binary}/include")
add_executable(granit_gpu_contract ${gpu_common_sources})
# 生命周期测试集中实例化大量协程模板，MSVC 的普通 COFF 节数不足。
set_property(SOURCE unit/gpu/mock/lifecycle_test.cpp APPEND PROPERTY
  COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")
caors_set_target_folder(granit_gpu_contract "Granit/Tests")
foreach(layer IN ITEMS render_graph rendering standard)
  get_target_property(sources granit_${layer} SOURCES)
  get_target_property(base granit_${layer} SOURCE_DIR)
  list(FILTER sources INCLUDE REGEX "[.]cpp$")
  list(TRANSFORM sources PREPEND "${base}/")
  target_sources(granit_gpu_contract PRIVATE ${sources})
endforeach()
target_include_directories(granit_gpu_contract PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/unit/gpu")
function(granit_configure_gpu_test target)
  target_compile_definitions(${target} PRIVATE GRANIT_GPU_STATIC_DEFINE)
  target_include_directories(${target} PRIVATE "${root}/include" "${generated}" "${root}/src/gpu")
  target_link_libraries(${target} PRIVATE granit_test_catch2_with_main
    caors::core caors::containers caors::platform)
  granit_use_caors_component(${target} PRIVATE diagnostics)
  if(granit_platform_SYSTEM STREQUAL "Windows" AND caors_linkage STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET ${target} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
      copy_if_different "$<TARGET_FILE:${granit_caors_runtime}>" "$<TARGET_FILE_DIR:${target}>")
  endif()
  target_compile_features(${target} PRIVATE cxx_std_20)
  caors_target_warnings(${target} LEVEL STRICT WARNINGS_AS_ERRORS ON)
endfunction()

granit_configure_gpu_test(granit_gpu_contract)
include(support/shaders/assets.cmake)
granit_test_shaders(granit_gpu_contract)
target_link_libraries(granit_gpu_contract PRIVATE granit::material_layout caors::async)
get_property(granit_build_modules GLOBAL PROPERTY CAORS_BUILD_MODULE_DIR)
include("${granit_build_modules}/caors_testing.cmake")
function(granit_contract group tag)
  add_test(NAME granit.${group} COMMAND granit_gpu_contract "${tag}")
  caors_configure_test(granit.${group} PROJECT granit TYPE unit MODULES ${ARGV2}
    TIMEOUT 30 LABELS ${ARGN})
endfunction()
foreach(layer IN ITEMS gpu render_graph rendering standard)
  add_subdirectory(unit/${layer})
endforeach()

# 与模拟设备分开链接，只替换 Vulkan 函数表，复用生产交换链和视图实现。
if(backend STREQUAL "VULKAN")
  find_package(Threads REQUIRED)
  caors_cache_source(vulkan_headers NAME Vulkan-Headers MARKER include/vulkan/vulkan_core.h)
  caors_cache_source(volk NAME volk MARKER volk.h)
  add_executable(granit_vulkan_retirement backends/vulkan/retirement.cpp
    "${root}/src/gpu/backends/vulkan/device.cpp"
    "${root}/src/gpu/backends/vulkan/swapchain.cpp"
    "${root}/src/gpu/backends/vulkan/resources.cpp")
  granit_configure_gpu_test(granit_vulkan_retirement)
  target_include_directories(granit_vulkan_retirement SYSTEM PRIVATE "${volk}")
  target_include_directories(granit_vulkan_retirement PRIVATE "${vulkan_headers}/include")
  target_link_libraries(granit_vulkan_retirement PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
  add_test(NAME granit.gpu.vulkan.retirement COMMAND granit_vulkan_retirement)
  set_tests_properties(granit.gpu.vulkan.retirement PROPERTIES LABELS "unit;gpu;vulkan" TIMEOUT 20)
endif()

function(granit_backend_page name target)
  set(template "${root}/tests/backends/common/lifecycle.html")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${template}")
  file(READ "${template}" page)
  string(REPLACE "lifecycle.js" "$<TARGET_FILE_NAME:${target}>" page "${page}")
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${name}.html" CONTENT "${page}")
endfunction()

# 真实设备故障注入只在仓库内部构建，安装消费者只使用公共制品。
if(GRANIT_GPU_TEST_LIVE OR granit_platform_SYSTEM STREQUAL "Emscripten")
  add_executable(granit_shader_fault backends/internal/shader_fault.cpp)
  target_link_libraries(granit_shader_fault PRIVATE granit::gpu)
  granit_use_caors_component(granit_shader_fault PRIVATE diagnostics)
  granit_test_shaders(granit_shader_fault)
  caors_target_warnings(granit_shader_fault LEVEL STRICT WARNINGS_AS_ERRORS ON)
  if(granit_platform_SYSTEM STREQUAL "Emscripten")
    granit_backend_page(shader_fault granit_shader_fault)
  else()
    add_test(NAME granit.gpu.shader_fault COMMAND granit_shader_fault)
    set_tests_properties(granit.gpu.shader_fault PROPERTIES LABELS "backend;gpu" TIMEOUT 45)
  endif()
endif()

# 内部生产者仅在静态验证程序中使用，不向动态库增加测试导出。
if(linkage STREQUAL "STATIC")
  add_executable(granit_gpu_progress backends/common/progress.cpp)
  target_link_libraries(granit_gpu_progress PRIVATE granit::gpu caors::platform)
  granit_use_caors_component(granit_gpu_progress PRIVATE diagnostics)
  target_include_directories(granit_gpu_progress PRIVATE "${root}/src/gpu")
  caors_target_warnings(granit_gpu_progress LEVEL STRICT WARNINGS_AS_ERRORS ON)
  if(granit_platform_SYSTEM STREQUAL "Emscripten")
    granit_backend_page(progress granit_gpu_progress)
  elseif(GRANIT_GPU_TEST_LIVE)
    add_test(NAME granit.gpu.progress COMMAND granit_gpu_progress)
    set_tests_properties(granit.gpu.progress PROPERTIES LABELS "backend;gpu" TIMEOUT 45)
  endif()
endif()
