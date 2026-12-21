# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# Shader Toolchain Release 的唯一锁定身份。该文件同时供源码树、安装 Consumer 和下载脚本读取。
set(GRANIT_SHADER_TOOLCHAIN_DAWN_VERSION "v20260720.160313")
set(GRANIT_SHADER_TOOLCHAIN_TINT_REVISION "0bc38adde72b79013536f8ce354b639ae19ae195")
set(GRANIT_SHADER_TOOLCHAIN_RELEASE_TAG
    "shader-toolchain-v20260720.160313-0bc38adde72b")
set(GRANIT_SHADER_TOOLCHAIN_RELEASE_BASE
    "https://github.com/synchronized/granit/releases/download/${GRANIT_SHADER_TOOLCHAIN_RELEASE_TAG}")

# 独立下载脚本和安装包消费者无需额外加载 CaorsBuild。
if(COMMAND caors_detect_platform)
  caors_detect_platform(PREFIX _granit_tint)
else()
  set(_granit_tint_HOST_SYSTEM "${CMAKE_HOST_SYSTEM_NAME}")
endif()

if(_granit_tint_HOST_SYSTEM STREQUAL "Windows")
  set(GRANIT_SHADER_TOOLCHAIN_PACKAGE_NAME
      "granit-shader-toolchain-v20260720.160313-windows-x64")
  set(GRANIT_SHADER_TOOLCHAIN_ARCHIVE_NAME "${GRANIT_SHADER_TOOLCHAIN_PACKAGE_NAME}.zip")
  set(GRANIT_SHADER_TOOLCHAIN_ARCHIVE_SHA256
      "4726f9dc631c25b5aec18db3b2a0c416b6d9b45b5050f2c6c71b66c28ea98626")
elseif(_granit_tint_HOST_SYSTEM STREQUAL "Linux")
  set(GRANIT_SHADER_TOOLCHAIN_PACKAGE_NAME
      "granit-shader-toolchain-v20260720.160313-linux-x64")
  set(GRANIT_SHADER_TOOLCHAIN_ARCHIVE_NAME "${GRANIT_SHADER_TOOLCHAIN_PACKAGE_NAME}.tar.gz")
  set(GRANIT_SHADER_TOOLCHAIN_ARCHIVE_SHA256
      "a0ad5b884f66ad924d4594289f11bf39dc661bde579b6bc8e85238c414de219c")
else()
  set(GRANIT_SHADER_TOOLCHAIN_PACKAGE_NAME "")
endif()
