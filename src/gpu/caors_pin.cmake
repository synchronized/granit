# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

set(granit_caors_version "0.15.0")
set(granit_caors_commit "9f4dd8b3165a04618d3d00f445a54a4273dd17ef")
set(granit_caors_url "https://codeload.github.com/synchronized/caors-core/tar.gz/${granit_caors_commit}")
set(granit_caors_sha256 "537798f331172a0e387b25daedd61a9eb74f784e05f92849cad4d44bf4eb09c9")

# 独立校验下载的源码制品，不在消费工程中下载或执行依赖构建。
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL granit_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配：${actual}")
  endif()
  message(STATUS "Caors ${granit_caors_version} / ${granit_caors_commit} / ${actual}")
endif()
