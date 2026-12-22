# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_session_probe LANGUAGES CXX)
enable_testing()
find_package(GranitShaderTools CONFIG REQUIRED)
if(NOT GranitShaderTools_CAORS_BUILD_VERSION)
  message(FATAL_ERROR "GranitShaderTools 未记录 CaorsBuild 版本，请重新安装匹配的宿主 SDK")
endif()
find_package(CaorsBuild "${GranitShaderTools_CAORS_BUILD_VERSION}" EXACT CONFIG REQUIRED)
find_package(Threads REQUIRED)
add_executable(session_probe probe.cpp)
target_link_libraries(session_probe PRIVATE granit::shader_tools slang::slang Threads::Threads)
caors_target_warnings(session_probe LEVEL STRICT WARNINGS_AS_ERRORS ON)
caors_detect_platform(PREFIX granit_platform)
if(granit_platform_SYSTEM STREQUAL "Windows")
  add_custom_command(TARGET session_probe POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
    copy_if_different "$<TARGET_RUNTIME_DLLS:session_probe>" "$<TARGET_FILE_DIR:session_probe>"
    COMMAND_EXPAND_LISTS)
endif()
add_test(NAME session_probe COMMAND session_probe)
