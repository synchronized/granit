# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 仅宿主编译器需要 Slang。目标 SDK 不下载、不导出编译器依赖。
set(granit_slang_version 2026.24.1)
set(GRANIT_SLANG_ROOT "" CACHE PATH "宿主 Slang SDK 根目录，留空使用锁定缓存")
if(NOT TARGET slang::slang)
  if(NOT GRANIT_SLANG_ROOT)
    if(granit_platform_HOST_SYSTEM STREQUAL "Windows")
      set(platform windows)
      set(marker cmake/slangConfig.cmake)
      set(digest ce59e80bc83f2d7356e77ee5bb91ba28fa22efed293c1215e1cf3ed99c2a4cd2)
    elseif(granit_platform_HOST_SYSTEM STREQUAL "Linux")
      set(platform linux)
      set(marker lib/cmake/slang/slangConfig.cmake)
      set(digest b5a083222eb21cbe85e33cabeed104685a3ed749ce1115a6d3fb19fd2753a34b)
    else()
      message(FATAL_ERROR "请设置 GRANIT_SLANG_ROOT 指向宿主 Slang SDK")
    endif()
    if(NOT granit_platform_HOST_ARCH MATCHES "^(AMD64|amd64|x86_64)$")
      message(FATAL_ERROR "自动获取仅支持 x86_64，请设置 GRANIT_SLANG_ROOT")
    endif()
    set(base "https://github.com/shader-slang/slang/releases/download/v${granit_slang_version}")
    caors_declare_dependency(slang-sdk ${granit_defaults} VERSION ${granit_slang_version}
      URL "${base}/slang-${granit_slang_version}-${platform}-x86_64.zip" SHA256 ${digest})
    # SDK 含多个顶层目录。保留布局并复用同一摘要的既有 ZIP 归档。
    caors_cache_source(GRANIT_SLANG_ROOT NAME slang-sdk LAYOUT AS_IS MARKER "${marker}")
  endif()
  find_package(slang ${granit_slang_version} EXACT CONFIG REQUIRED
    PATHS "${GRANIT_SLANG_ROOT}" NO_DEFAULT_PATH)
endif()
