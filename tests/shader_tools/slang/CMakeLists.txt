# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_slang_probe LANGUAGES CXX)
find_package(Granit CONFIG REQUIRED COMPONENTS rendering)
add_executable(slang_draw draw.cpp inputs.cpp)
target_include_directories(slang_draw PRIVATE "${PROBE_DIR}")
target_link_libraries(slang_draw PRIVATE granit::rendering)
if(WIN32)
  add_custom_command(TARGET slang_draw POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
    copy_if_different $<TARGET_RUNTIME_DLLS:slang_draw> $<TARGET_FILE_DIR:slang_draw>
    COMMAND_EXPAND_LISTS)
elseif(EMSCRIPTEN)
  configure_file(../../backends/common/lifecycle.html lifecycle.html COPYONLY)
  set_target_properties(slang_draw PROPERTIES OUTPUT_NAME lifecycle)
endif()
