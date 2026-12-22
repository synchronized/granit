# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

set(GRANIT_TEST_SHADER_DIR "${CMAKE_CURRENT_LIST_DIR}/../../assets/shaders" CACHE PATH
  "含 standard.grshlib 和 test.grshlib 的双目标测试资源目录")

function(granit_test_shaders target)
  if(COMMAND caors_detect_platform)
    caors_detect_platform(PREFIX shader_target)
  else()
    set(shader_target_SYSTEM "${CMAKE_SYSTEM_NAME}")
  endif()
  set(dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
  if(shader_target_SYSTEM STREQUAL "Emscripten")
    set(dir "/shaders")
  endif()
  foreach(name IN ITEMS standard.grshlib test.grshlib)
    set(asset "${GRANIT_TEST_SHADER_DIR}/${name}")
    if(NOT EXISTS "${asset}" OR IS_DIRECTORY "${asset}")
      message(FATAL_ERROR "缺少测试着色器程序库：${asset}")
    endif()
    if(shader_target_SYSTEM STREQUAL "Emscripten")
      # 浏览器和 Node 共用虚拟文件系统，归档变化时重新链接。
      target_link_options(${target} PRIVATE "SHELL:--embed-file '${asset}@${dir}/${name}'")
      set_property(TARGET ${target} APPEND PROPERTY LINK_DEPENDS "${asset}")
    else()
      configure_file("${asset}" "${dir}/${name}" COPYONLY)
    endif()
  endforeach()
  # 安装探针从运行目录加载，避免编译进生产树的绝对路径。
  if(NOT shader_target_SYSTEM STREQUAL "Emscripten" AND ARGV1 STREQUAL "RELOCATABLE")
    set(dir "shaders")
  endif()
  target_compile_definitions(${target} PRIVATE GRANIT_TEST_SHADER_DIR="${dir}")
endfunction()
