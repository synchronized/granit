# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

include_guard(GLOBAL)

function(granit_embed_shader_library)
  cmake_parse_arguments(PARSE_ARGV 0 arg "" "TARGET;INPUT;OUTPUT;NAMESPACE;COMPILER" "")
  if(arg_UNPARSED_ARGUMENTS OR arg_KEYWORDS_MISSING_VALUES OR NOT DEFINED arg_TARGET
      OR NOT DEFINED arg_INPUT OR NOT DEFINED arg_OUTPUT)
    message(FATAL_ERROR "granit_embed_shader_library 需要 TARGET、INPUT 和 OUTPUT")
  endif()
  if(NOT TARGET "${arg_TARGET}")
    message(FATAL_ERROR "找不到嵌入着色器库的目标 ${arg_TARGET}")
  endif()

  # 交叉构建只运行宿主工具，不能直接执行目标平台的编译器。
  if(DEFINED arg_COMPILER)
    set(_granit_embed_compiler "${arg_COMPILER}")
  elseif(TARGET granit_shader_compiler)
    get_target_property(imported granit_shader_compiler IMPORTED)
    if(imported OR NOT CMAKE_CROSSCOMPILING)
      set(_granit_embed_compiler granit_shader_compiler)
    endif()
  endif()
  if(NOT DEFINED _granit_embed_compiler)
    find_program(_granit_embed_compiler NAMES granit_shader_compiler
      NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
  endif()

  cmake_path(ABSOLUTE_PATH arg_INPUT NORMALIZE)
  cmake_path(ABSOLUTE_PATH arg_OUTPUT BASE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" NORMALIZE)
  cmake_path(GET arg_OUTPUT PARENT_PATH directory)
  if(arg_INPUT STREQUAL arg_OUTPUT)
    message(FATAL_ERROR "输出头不能覆盖输入归档")
  endif()
  set(options)
  if(DEFINED arg_NAMESPACE)
    list(APPEND options --namespace "${arg_NAMESPACE}")
  endif()
  add_custom_command(OUTPUT "${arg_OUTPUT}"
    COMMAND "${_granit_embed_compiler}" embed "${arg_INPUT}" "${arg_OUTPUT}" ${options}
    DEPENDS "${arg_INPUT}" "${_granit_embed_compiler}" VERBATIM)
  # OUTPUT 规则只在声明目录内关联源文件。目标由其他目录创建时显式连接构建顺序。
  get_target_property(owner "${arg_TARGET}" BINARY_DIR)
  if(owner STREQUAL CMAKE_CURRENT_BINARY_DIR)
    target_sources("${arg_TARGET}" PRIVATE "${arg_OUTPUT}")
  else()
    string(SHA256 id "${arg_OUTPUT}")
    add_custom_target("granit_embed_${id}" DEPENDS "${arg_OUTPUT}")
    add_dependencies("${arg_TARGET}" "granit_embed_${id}")
  endif()
  target_include_directories("${arg_TARGET}" PRIVATE "${directory}")
endfunction()
