# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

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
