# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

add_subdirectory(model_viewer)
if(NOT granit_platform_SYSTEM STREQUAL "Emscripten")
  add_subdirectory(headless)
endif()
