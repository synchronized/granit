# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)

get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT preset MATCHES "^(windows-(msvc|clang)|linux-(clang|gcc))(-static)?-release$"
   AND NOT preset STREQUAL "emscripten-release")
  message(FATAL_ERROR "需要支持的 Release preset")
endif()
function(run)
  execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${repo}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()
set(options -DBUILD_TESTING=ON)
if(DEFINED trace_retirement AND NOT preset STREQUAL "emscripten-release")
  list(APPEND options "-DGRANIT_GPU_TEST_RETIREMENT_TRACE=${trace_retirement}")
endif()
run("${CMAKE_COMMAND}" --preset "${preset}" ${options})
run("${CMAKE_COMMAND}" --build --preset "${preset}")
set(filters)
if(unit_only)
  if("$ENV{GRANIT_CANDIDATE}" STREQUAL "ON")
    message(FATAL_ERROR "候选验收必须运行完整测试")
  endif()
  list(APPEND filters -L "^unit$")
endif()
run("${CMAKE_CTEST_COMMAND}" --preset "${preset}" --no-tests=error --output-on-failure ${filters})
