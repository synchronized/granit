# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_async_consumer LANGUAGES CXX)

find_package(Granit CONFIG REQUIRED)
find_package(CaorsBuild CONFIG REQUIRED)
caors_detect_platform(PREFIX async_target)
add_executable(lifecycle ../../backends/common/async.cpp)
target_compile_definitions(lifecycle PRIVATE GRANIT_ASYNC_STANDALONE)
target_link_libraries(lifecycle PRIVATE granit::gpu caors::async)
caors_target_warnings(lifecycle LEVEL STRICT WARNINGS_AS_ERRORS ON)

if(async_target_SYSTEM STREQUAL "Emscripten")
  configure_file(../../backends/common/lifecycle.html lifecycle.html COPYONLY)
else()
  enable_testing()
  add_test(NAME async_gpu COMMAND lifecycle)
  set_tests_properties(async_gpu PROPERTIES TIMEOUT 30)
  if(async_target_SYSTEM STREQUAL "Windows")
    set_tests_properties(async_gpu PROPERTIES ENVIRONMENT_MODIFICATION
      "PATH=path_list_prepend:$<TARGET_FILE_DIR:granit::gpu>")
  endif()
endif()
