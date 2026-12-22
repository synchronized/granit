# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

set(granit_caors_build_version "0.2.0")
set(granit_caors_build_sha256 "ae2b31bee69abd5a06d21f7ac6ca27fe926f1ec093bce9f01c03e5010d8bd459")

set(granit_caors_version "0.20.0")
set(granit_caors_release "https://github.com/synchronized/caors-core/releases/download")
set(granit_caors_url
  "${granit_caors_release}/v${granit_caors_version}/caors-${granit_caors_version}.tar.gz")
set(granit_caors_sha256 "57b327edc56aa61e68f1f199d4055a6b4a93ee77b96d4228c5365aa4fa6357bc")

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
