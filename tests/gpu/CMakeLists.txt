# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 用户关闭 BUILD_TESTING 时不会加载或下载任何测试依赖。
if(NOT DEFINED GRANIT_DEPENDENCY_POLICY)
  set(GRANIT_DEPENDENCY_POLICY auto)
endif()
if(NOT DEFINED GRANIT_DEPENDENCY_SOURCE_CACHE_DIR)
  set(GRANIT_DEPENDENCY_SOURCE_CACHE_DIR "${root}/vendor/cache")
endif()
# 复用仓库的 Catch2 解析逻辑，不触发旧工程的 Unity 初始化。
option(GRANIT_DEPENDENCY_OFFLINE "只使用已缓存的测试依赖" OFF)
set(GRANIT_BUILD_TESTING OFF)
include("${root}/cmake/granit_test_dependencies.cmake")
granit_prepare_catch2_test_dependency()

find_package(caors ${granit_caors_version} EXACT CONFIG REQUIRED COMPONENTS containers diagnostics)
add_executable(granit_gpu_contract submission_test.cpp mock_backend_test.cpp fault_test.cpp
  diagnostics_test.cpp resource_test.cpp lifecycle_test.cpp "${root}/src/gpu/device.cpp")
target_compile_definitions(granit_gpu_contract PRIVATE GRANIT_GPU_STATIC_DEFINE)
target_include_directories(granit_gpu_contract PRIVATE "${root}/include" "${generated}")
target_include_directories(granit_gpu_contract PRIVATE "${root}/src/gpu")
target_link_libraries(granit_gpu_contract PRIVATE granit_test_catch2_with_main
  caors::containers caors::diagnostics)
if(WIN32 AND caors_linkage STREQUAL "SHARED_LIBRARY")
  add_custom_command(TARGET granit_gpu_contract POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
    copy_if_different "$<TARGET_FILE:caors_runtime::caors>" "$<TARGET_FILE_DIR:granit_gpu_contract>")
endif()
target_compile_features(granit_gpu_contract PRIVATE cxx_std_20)
caors_target_warnings(granit_gpu_contract LEVEL STRICT WARNINGS_AS_ERRORS ON)
add_test(NAME granit.gpu.submission COMMAND granit_gpu_contract "~[mock]~[fault]~[diagnostics]~[resource]~[lifecycle]")
add_test(NAME granit.gpu.mock COMMAND granit_gpu_contract "[mock]")
add_test(NAME granit.gpu.fault COMMAND granit_gpu_contract "[fault]")
add_test(NAME granit.gpu.diagnostics COMMAND granit_gpu_contract "[diagnostics]")
add_test(NAME granit.gpu.resource COMMAND granit_gpu_contract "[resource]")
add_test(NAME granit.gpu.lifecycle COMMAND granit_gpu_contract "[lifecycle]")
