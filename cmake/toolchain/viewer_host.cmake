# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

include(ExternalProject)

# 只供根工程 Web 示例使用，宿主工具不参与目标 SDK 的链接或安装。
function(granit_prepare_viewer_host)
  if(NOT viewer_tint)
    set(GRANIT_SHADER_TOOLCHAIN_MODE auto CACHE STRING "Web 示例的 Tint 获取模式")
    set(GRANIT_SHADER_TOOLCHAIN_CACHE_DIR "${granit_cache_root}" CACHE PATH "Tint 缓存")
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/granit_shader_toolchain.cmake")
    granit_find_shader_toolchain()
    if(NOT GRANIT_TINT_EXECUTABLE)
      message(FATAL_ERROR "Web 示例需要宿主 Tint，请指定 GRANIT_TINT_EXECUTABLE 或预生成头")
    endif()
    set(viewer_tint "${GRANIT_TINT_EXECUTABLE}" PARENT_SCOPE)
  endif()
  if(granit_shader_compiler OR TARGET granit_shader_compiler)
    return()
  endif()

  set(dir "${CMAKE_BINARY_DIR}/viewer-host")
  set(compiler "${dir}/bin/granit_shader_compiler")
  if(granit_platform_HOST_SYSTEM STREQUAL "Windows")
    string(APPEND compiler ".exe")
  endif()
  find_program(GRANIT_HOST_CXX_COMPILER NAMES clang++ g++ cl REQUIRED NO_CMAKE_FIND_ROOT_PATH)
  find_program(GRANIT_HOST_C_COMPILER NAMES clang gcc cl REQUIRED NO_CMAKE_FIND_ROOT_PATH)
  set(args)
  foreach(key IN ITEMS GRANIT_CAORS_SOURCE_DIR GRANIT_SLANG_ROOT)
    if(DEFINED ${key})
      list(APPEND args "-D${key}=${${key}}")
    endif()
  endforeach()
  if(CaorsBuild_DIR)
    list(APPEND args "-DCaorsBuild_DIR=${CaorsBuild_DIR}")
  endif()
  # 外层 Ninja 看不到宿主工程的头文件依赖。每次交给内层构建系统做增量检查。
  ExternalProject_Add(granit_viewer_host
    SOURCE_DIR "${CMAKE_SOURCE_DIR}" BINARY_DIR "${dir}" CMAKE_GENERATOR Ninja
    CMAKE_ARGS -DCMAKE_TOOLCHAIN_FILE:FILEPATH= -DCMAKE_BUILD_TYPE=Release
      "-DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>"
      "-DCMAKE_C_COMPILER=${GRANIT_HOST_C_COMPILER}"
      "-DCMAKE_CXX_COMPILER=${GRANIT_HOST_CXX_COMPILER}"
      # 始终传入解析后的值，外层撤销离线选项后内层缓存也随之恢复。
      "-DCAORS_BUILD_CACHE_DIR=${granit_cache_root}"
      "-DCAORS_BUILD_OFFLINE=${granit_cache_offline}"
      "-DCAORS_BUILD_LOCK_TIMEOUT=${granit_cache_timeout}" ${args}
      -DGRANIT_BUILD_RUNTIME=OFF -DGRANIT_BUILD_SHADER_TOOLS=ON
      -DGRANIT_BUILD_EXAMPLES=OFF -DBUILD_SHARED_LIBS=OFF -DBUILD_TESTING=OFF
    BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --target granit_shader_compiler
    BUILD_ALWAYS TRUE BUILD_BYPRODUCTS "${compiler}"
    INSTALL_COMMAND "" EXCLUDE_FROM_ALL TRUE)
  add_executable(granit_shader_compiler IMPORTED)
  set_target_properties(granit_shader_compiler PROPERTIES IMPORTED_LOCATION "${compiler}")
  add_dependencies(granit_shader_compiler granit_viewer_host)
endfunction()
