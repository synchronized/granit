# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

set(granit_caors_version "0.14.0")
set(granit_caors_commit "f5ba64239854061fd66df438feb84ac4a9e3e95e")
set(granit_caors_sha256 "0f81af47aaa37bbdcbdcfd7f5057ed8781505492ef0505d0c125432057a68aae")

# 独立校验下载的源码制品，不在消费工程中下载或执行依赖构建。
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL granit_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配：${actual}")
  endif()
  message(STATUS "Caors ${granit_caors_version} / ${granit_caors_commit} / ${actual}")
endif()
