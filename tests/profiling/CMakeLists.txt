# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_timeline_probe LANGUAGES CXX)

# 仅编译独立探针。复用 Caors 的锁定版本，不将 Tracy 客户端链接进产品。
set(deps "${CMAKE_CURRENT_LIST_DIR}/../../cmake/dependencies")
include("${deps}/caors_build.cmake")
granit_configure_build()
include("${deps}/caors_pin.cmake")
granit_declare_caors()
caors_cache_source(core NAME caors MARKER cmake/caors_dependency_catalog.cmake)
include("${core}/cmake/caors_dependency_catalog.cmake")
caors_declare_dependency(Tracy VERSION "${CAORS_TRACY_VERSION}"
  URL "${CAORS_TRACY_URL}" SHA256 "${CAORS_TRACY_SHA256}")
caors_cache_source(tracy NAME Tracy MARKER public/tracy/TracyVulkan.hpp)
include("${deps}/catalog.cmake")
granit_declare_vulkan()
caors_cache_source(headers NAME Vulkan-Headers MARKER include/vulkan/vulkan.h)

add_library(timeline_probe OBJECT timeline.cpp)
target_compile_features(timeline_probe PRIVATE cxx_std_20)
target_compile_definitions(timeline_probe PRIVATE TRACY_ENABLE TRACY_ON_DEMAND TRACY_NO_CALLSTACK
  TRACY_NO_SYSTEM_TRACING TRACY_NO_CODE_TRANSFER TRACY_NO_BROADCAST TRACY_NO_VSYNC_CAPTURE
  TRACY_ONLY_LOCALHOST)
target_include_directories(timeline_probe SYSTEM PRIVATE "${tracy}/public" "${headers}/include")
caors_target_warnings(timeline_probe LEVEL STRICT WARNINGS_AS_ERRORS ON)
