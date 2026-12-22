# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)

# 在独立构建目录运行。清单描述 Core 的源码回退集合，不代表实际安装或链接的包。
if(NOT profile MATCHES "^(native|web)$" OR NOT mode MATCHES "^(plan|prepare|verify)$")
  message(FATAL_ERROR "请指定 profile=native 或 web，mode=plan、prepare 或 verify")
endif()
set(deps "${CMAKE_CURRENT_LIST_DIR}/../cmake/dependencies")
include("${deps}/caors_build.cmake")
granit_configure_build()
include("${deps}/catalog.cmake")
granit_declare_caors()
set(packages caors glm Catch2)
if(profile STREQUAL "native")
  granit_declare_vulkan()
  granit_declare_spirv()
  list(APPEND packages Vulkan-Headers volk SPIRV-Headers SPIRV-Reflect)
endif()

set(manifest "${CMAKE_CURRENT_BINARY_DIR}/${profile}.json")
caors_export_dependency_manifest(OUTPUT "${manifest}" OUT_KEY key DEPENDENCIES ${packages})
file(WRITE "${profile}.key" "${key}\n")
if(mode STREQUAL "prepare")
  caors_prepare_archives(MANIFEST "${manifest}")
endif()
if(NOT mode STREQUAL "plan")
  caors_verify_archives(MANIFEST "${manifest}")
endif()
