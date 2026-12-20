# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

find_program(validator spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
find_program(tint tint REQUIRED)
add_test(NAME example.shader_program COMMAND "${CMAKE_COMMAND}"
  "-Dprogram=$<TARGET_FILE:granit_shader_program>" "-Dvalidator=${validator}" "-Dtint=${tint}"
  -P "${CMAKE_CURRENT_LIST_DIR}/run.cmake")
set_tests_properties(example.shader_program PROPERTIES LABELS "examples;shader_tools" TIMEOUT 60)
