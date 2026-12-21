# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

target_sources(granit_gpu PRIVATE
  "${CMAKE_CURRENT_LIST_DIR}/device.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/swapchain.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/resources.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/shader.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/pipeline.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/command.cpp"
)
# 后端私有使用 WebGPU 头，最终程序链接同一份 Emscripten Port。
target_compile_options(granit_gpu PRIVATE "--use-port=emdawnwebgpu:cpp_bindings=false")
target_link_options(granit_gpu INTERFACE "--use-port=emdawnwebgpu:cpp_bindings=false")
