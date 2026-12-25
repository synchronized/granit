# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

set(granit_caors_build_version "0.3.0")
set(granit_caors_build_sha256 "a81773746da8042dfed0f1f2bad616d0cd8aef857879633d91f756883462c546")

set(granit_caors_version "0.22.0")
set(granit_caors_release "https://github.com/synchronized/caors-core/releases/download")
set(granit_caors_url
  "${granit_caors_release}/v${granit_caors_version}/caors-${granit_caors_version}.tar.gz")
set(granit_caors_sha256 "1b2314efb142d2e70ee5bc8535c106ff8e88ba6130cc746b4dc0da7440434e94")

function(granit_declare_caors)
  caors_declare_dependency(caors ${ARGN} VERSION "${granit_caors_version}"
    URL "${granit_caors_url}" SHA256 "${granit_caors_sha256}")
endfunction()

# 独立校验下载的源码制品，不在消费工程中下载或执行依赖构建。
if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  file(SHA256 "${archive}" actual)
  if(NOT actual STREQUAL granit_caors_sha256)
    message(FATAL_ERROR "Caors 源码归档摘要不匹配：${actual}")
  endif()
  message(STATUS "Caors ${granit_caors_version} / ${actual}")
endif()
