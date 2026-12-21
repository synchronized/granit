# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# Shader 前端工具只在资产构建阶段使用，不应成为 granit 核心目标的链接或安装依赖。
include("${CMAKE_CURRENT_LIST_DIR}/GranitShaderToolchainLock.cmake")
set(
  GRANIT_SHADER_TOOLCHAIN_MODE
  "system"
  CACHE STRING
  "Shader 工具链获取模式：off、system、auto 或 download"
)
set_property(CACHE GRANIT_SHADER_TOOLCHAIN_MODE PROPERTY STRINGS off system auto download)
set(
  GRANIT_SHADER_TOOLCHAIN_CACHE_DIR
  "${CMAKE_BINARY_DIR}/toolchains"
  CACHE PATH
  "锁定 Shader 工具链下载缓存目录"
)
set(
  GRANIT_SHADER_TOOLCHAIN_POLICY
  "compatible"
  CACHE STRING
  "Shader 工具链策略：compatible、locked 或 unchecked"
)
set_property(
  CACHE GRANIT_SHADER_TOOLCHAIN_POLICY
  PROPERTY STRINGS compatible locked unchecked
)
set(GRANIT_TINT_REVISION "" CACHE STRING "Tint/Dawn 的实际源码修订号")

set(
  GRANIT_SHADER_TOOLCHAIN_ROOT
  ""
  CACHE PATH
  "包含 bin/tint 的 Granit Shader 工具链根目录"
)
set(GRANIT_TINT_EXECUTABLE "" CACHE FILEPATH "Tint 可执行文件")

function(granit_find_shader_toolchain)
  if(NOT GRANIT_SHADER_TOOLCHAIN_MODE STREQUAL "off" AND
    NOT GRANIT_SHADER_TOOLCHAIN_MODE STREQUAL "system" AND
    NOT GRANIT_SHADER_TOOLCHAIN_MODE STREQUAL "auto" AND
    NOT GRANIT_SHADER_TOOLCHAIN_MODE STREQUAL "download")
    message(FATAL_ERROR "GRANIT_SHADER_TOOLCHAIN_MODE 必须是 off、system、auto 或 download")
  endif()
  if(NOT GRANIT_SHADER_TOOLCHAIN_POLICY STREQUAL "compatible" AND
    NOT GRANIT_SHADER_TOOLCHAIN_POLICY STREQUAL "locked" AND
    NOT GRANIT_SHADER_TOOLCHAIN_POLICY STREQUAL "unchecked")
    message(FATAL_ERROR "GRANIT_SHADER_TOOLCHAIN_POLICY 必须是 compatible、locked 或 unchecked")
  endif()

  if(GRANIT_SHADER_TOOLCHAIN_MODE STREQUAL "off")
    set(GRANIT_TINT_EXECUTABLE "" CACHE FILEPATH "Tint 可执行文件" FORCE)
    set(GRANIT_TINT_EXECUTABLE "" PARENT_SCOPE)
    message(STATUS "Granit Shader Toolchain: 已禁用")
    return()
  endif()
  # 自动下载的根目录也会写入缓存。再次配置仍须校验，显式指定的其他目录由宿主管理。
  set(result_file "${CMAKE_BINARY_DIR}/granit-shader-toolchain-root.txt")
  set(managed_root "${GRANIT_MANAGED_SHADER_TOOLCHAIN_ROOT}")
  # 旧构建目录只记录了下载脚本的输出文件。
  if(NOT managed_root AND EXISTS "${result_file}")
    file(READ "${result_file}" managed_root)
  endif()
  if((GRANIT_SHADER_TOOLCHAIN_MODE STREQUAL "download" AND NOT GRANIT_SHADER_TOOLCHAIN_ROOT)
      OR (GRANIT_SHADER_TOOLCHAIN_MODE MATCHES "^(auto|download)$" AND managed_root
          AND GRANIT_SHADER_TOOLCHAIN_ROOT STREQUAL managed_root))
    set(cache_args)
    foreach(key IN ITEMS CAORS_BUILD_OFFLINE GRANIT_DEPENDENCY_OFFLINE
        FETCHCONTENT_FULLY_DISCONNECTED CAORS_BUILD_LOCK_TIMEOUT)
      if(DEFINED ${key})
        list(APPEND cache_args "-D${key}=${${key}}")
      endif()
    endforeach()
    execute_process(
      COMMAND
        "${CMAKE_COMMAND}" "-DDESTINATION=${GRANIT_SHADER_TOOLCHAIN_CACHE_DIR}"
        ${cache_args} "-DRESULT_FILE=${result_file}" -P
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/download_shader_toolchain.cmake"
      RESULT_VARIABLE download_result ENCODING UTF-8
    )
    if(NOT download_result EQUAL 0 OR NOT EXISTS "${result_file}")
      message(FATAL_ERROR "无法获取锁定的 Granit Shader Toolchain")
    endif()
    file(READ "${result_file}" downloaded_root)
    set(GRANIT_MANAGED_SHADER_TOOLCHAIN_ROOT "${downloaded_root}" CACHE INTERNAL
        "由下载脚本管理的 Tint 目录")
    set(GRANIT_SHADER_TOOLCHAIN_ROOT "${downloaded_root}" CACHE PATH
        "包含 bin/tint 的 Granit Shader 工具链根目录" FORCE)
    set(GRANIT_TINT_EXECUTABLE "" CACHE FILEPATH "Tint 可执行文件" FORCE)
    set(GRANIT_TINT_REVISION "${GRANIT_SHADER_TOOLCHAIN_TINT_REVISION}" CACHE STRING
        "Tint/Dawn 的实际源码修订号" FORCE)
  endif()
  if(GRANIT_SHADER_TOOLCHAIN_ROOT)
    set(granit_shader_toolchain_bin "${GRANIT_SHADER_TOOLCHAIN_ROOT}/bin")
  endif()

  if(NOT GRANIT_TINT_EXECUTABLE)
    if(granit_shader_toolchain_bin AND
       EXISTS "${granit_shader_toolchain_bin}/tint${CMAKE_EXECUTABLE_SUFFIX}")
      set(granit_tint_executable
          "${granit_shader_toolchain_bin}/tint${CMAKE_EXECUTABLE_SUFFIX}")
    else()
      find_program(
        granit_tint_executable
        NAMES tint
        HINTS "${granit_shader_toolchain_bin}"
      )
    endif()
    set(GRANIT_TINT_EXECUTABLE "${granit_tint_executable}" CACHE FILEPATH "Tint 可执行文件" FORCE)
  endif()
  set(granit_tint_usable OFF)
  if(GRANIT_TINT_EXECUTABLE)
    execute_process(
      COMMAND "${GRANIT_TINT_EXECUTABLE}" --help
      RESULT_VARIABLE granit_tint_probe_result
      OUTPUT_VARIABLE granit_tint_probe_output
      ERROR_VARIABLE granit_tint_probe_error
    )
    set(granit_tint_probe_text "${granit_tint_probe_output}${granit_tint_probe_error}")
    # 当前锁定 Tint 的帮助命令会返回 1；能力文本比该退出码更适合作为兼容性探针。
    if(GRANIT_SHADER_TOOLCHAIN_POLICY STREQUAL "unchecked")
      set(granit_tint_usable ON)
      message(WARNING "Granit Shader Toolchain: Tint 未执行能力约束检查")
    else()
      string(FIND "${granit_tint_probe_text}" "--input-format" granit_tint_input_format_offset)
      string(FIND "${granit_tint_probe_text}" "wgsl" granit_tint_wgsl_offset)
      string(FIND "${granit_tint_probe_text}" "spirv" granit_tint_spirv_offset)
      string(FIND "${granit_tint_probe_text}" "--format" granit_tint_format_offset)
      if(NOT granit_tint_input_format_offset EQUAL -1 AND
         NOT granit_tint_wgsl_offset EQUAL -1 AND
         NOT granit_tint_spirv_offset EQUAL -1 AND
         NOT granit_tint_format_offset EQUAL -1)
        set(granit_tint_usable ON)
        message(
          STATUS
          "Granit Shader Toolchain: Tint ${GRANIT_SHADER_TOOLCHAIN_DAWN_VERSION} 能力可用"
        )
      else()
        message(STATUS "Granit Shader Toolchain: Tint 缺少锁定工作流要求的转换能力")
      endif()
    endif()
    if(GRANIT_SHADER_TOOLCHAIN_POLICY STREQUAL "locked" AND granit_tint_usable AND
       NOT GRANIT_TINT_REVISION STREQUAL GRANIT_SHADER_TOOLCHAIN_TINT_REVISION)
      message(
        FATAL_ERROR
        "locked 策略要求 GRANIT_TINT_REVISION=${GRANIT_SHADER_TOOLCHAIN_TINT_REVISION}"
      )
    endif()
  endif()

  if(NOT granit_tint_usable)
    set(GRANIT_TINT_EXECUTABLE "" CACHE FILEPATH "Tint 可执行文件" FORCE)
  endif()
  if(GRANIT_SHADER_TOOLCHAIN_MODE STREQUAL "auto" AND
     NOT GRANIT_TINT_EXECUTABLE AND
     NOT GRANIT_SHADER_TOOLCHAIN_ROOT)
    set(GRANIT_SHADER_TOOLCHAIN_MODE "download")
    granit_find_shader_toolchain()
    set(GRANIT_SHADER_TOOLCHAIN_ROOT "${GRANIT_SHADER_TOOLCHAIN_ROOT}" PARENT_SCOPE)
    set(GRANIT_TINT_EXECUTABLE "${GRANIT_TINT_EXECUTABLE}" PARENT_SCOPE)
    return()
  endif()
  set(GRANIT_TINT_EXECUTABLE "${GRANIT_TINT_EXECUTABLE}" PARENT_SCOPE)
endfunction()
