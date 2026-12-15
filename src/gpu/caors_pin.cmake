# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

set(granit_caors_version "0.13.0")
set(granit_caors_commit "c60a5ebbd61550476b8b583779e352d0682ce225")
set(granit_caors_sha256 "e8b4e8c79cd0c42f54d21d5f6a7a9caf7445dab7d6f85ab5cf77fe1c3516d00e")

# 独立校验下载的源码制品，不在消费工程中下载或执行依赖构建。
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL granit_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配：${actual}")
  endif()
  message(STATUS "Caors ${granit_caors_version} / ${granit_caors_commit} / ${actual}")
endif()
