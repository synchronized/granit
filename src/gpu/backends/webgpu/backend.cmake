# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

target_sources(granit_gpu PRIVATE
  "${CMAKE_CURRENT_LIST_DIR}/device.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/swapchain.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/resources.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/pipeline.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/command.cpp"
)
include("${root}/cmake/granit_web.cmake")
granit_target_webgpu(granit_gpu)
