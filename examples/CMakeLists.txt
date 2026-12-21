# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

if(granit_platform_SYSTEM STREQUAL "Emscripten")
  message(FATAL_ERROR "Model Viewer 当前仅支持桌面平台，请关闭 GRANIT_BUILD_EXAMPLES")
endif()
add_subdirectory(model_viewer)
add_subdirectory(headless)
