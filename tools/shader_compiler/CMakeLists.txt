# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

add_executable(granit_shader_compiler main.cpp compile.cpp standard.cpp inspect.cpp embed.cpp)
granit_use_cli11(granit_shader_compiler)
target_link_libraries(granit_shader_compiler PRIVATE granit::shader_tools)
caors_target_warnings(granit_shader_compiler LEVEL STRICT WARNINGS_AS_ERRORS ON)
if(granit_platform_SYSTEM STREQUAL "Windows")
  add_custom_command(TARGET granit_shader_compiler POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "$<TARGET_FILE:slang::slang>" "$<TARGET_FILE_DIR:granit_shader_compiler>")
  get_target_property(runtime ${granit_caors_runtime} TYPE)
  if(runtime STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET granit_shader_compiler POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:${granit_caors_runtime}>" "$<TARGET_FILE_DIR:granit_shader_compiler>")
  endif()
endif()
