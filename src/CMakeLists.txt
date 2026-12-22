# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 两个包使用同一套 GPU 值类型，宿主独立安装时无需配置设备目标。
set(granit_shader_headers
  "${root}/include/granit/gpu/shader/stage.h"
  "${root}/include/granit/gpu/shader/format.h"
  "${root}/include/granit/gpu/shader/archive.h"
  "${root}/include/granit/gpu/shader/binding.h"
  "${root}/include/granit/gpu/shader/reflection.h"
  "${root}/include/granit/gpu/shader/artifact.h")
add_subdirectory(material_layout)
if(GRANIT_BUILD_RUNTIME)
  add_subdirectory(gpu)
  add_subdirectory(render_graph)
  add_subdirectory(rendering)
  add_subdirectory(standard)
endif()
if(granit_host_tools)
  if(GRANIT_BUILD_SHADER_TOOLS)
    add_subdirectory(shader_tools)
  else()
    # 仅供示例生成资源时不随运行库安装。
    add_subdirectory(shader_tools EXCLUDE_FROM_ALL)
  endif()
endif()
