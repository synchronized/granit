# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 仅在启用测试时加载。与 Caors 0.14 的 Catch2 归档使用同一内容键。
function(granit_prepare_gpu_catch2)
  set(policy "${GRANIT_DEPENDENCY_CATCH2}")
  if(NOT policy)
    set(policy "${GRANIT_DEPENDENCY_POLICY}")
  endif()
  if(NOT policy)
    set(policy auto)
  endif()
  if(NOT policy MATCHES "^(auto|system|download)$")
    message(FATAL_ERROR "未知 Catch2 获取策略：${policy}")
  endif()
  if(NOT policy STREQUAL "download")
    if(NOT TARGET Catch2::Catch2WithMain AND NOT TARGET Catch2::Catch2)
      find_package(Catch2 3 CONFIG QUIET)
    endif()
    if(TARGET Catch2::Catch2WithMain OR TARGET Catch2::Catch2)
      if(DEFINED Catch2_VERSION AND Catch2_VERSION VERSION_LESS 3)
        message(FATAL_ERROR "需要 Catch2 3.x")
      endif()
      if(TARGET Catch2::Catch2WithMain)
        add_library(granit_test_catch2_with_main INTERFACE)
        target_link_libraries(granit_test_catch2_with_main INTERFACE Catch2::Catch2WithMain)
      else()
        add_library(granit_test_catch2_with_main STATIC "${root}/tests/support/catch_main.cpp")
        target_compile_features(granit_test_catch2_with_main PUBLIC cxx_std_20)
        target_link_libraries(granit_test_catch2_with_main PUBLIC Catch2::Catch2)
      endif()
      return()
    endif()
    if(policy STREQUAL "system")
      message(FATAL_ERROR "未找到 Catch2 3.x，system 策略禁止下载")
    endif()
  endif()

  set(cache_root "${GRANIT_DEPENDENCY_SOURCE_CACHE_DIR}")
  if(NOT cache_root)
    set(cache_root "${root}/vendor/cache")
  endif()
  get_filename_component(cache_root "${cache_root}" ABSOLUTE)
  set(sha "1a89a8a42d387f8cd319b0c3ba94d9da02ce129c0e4f1b0b0aa35310f5397403")
  set(url "https://codeload.github.com/catchorg/Catch2/tar.gz/6ee0826dcae55ed1e06b2c5701981221e979e1e6")
  set(offline OFF)
  if(GRANIT_DEPENDENCY_OFFLINE)
    set(offline ON)
  endif()
  caors_cache_source(GRANIT_CATCH2_DIR NAME catch2 ROOT "${cache_root}" URL "${url}"
    SHA256 "${sha}" MARKER extras/catch_amalgamated.cpp OFFLINE "${offline}" TIMEOUT 300)

  set(CATCH_CONFIG_DEFAULT_REPORTER "console")
  set(CATCH_CONFIG_CONSOLE_WIDTH 80)
  set(granit_catch2_generated_dir "${CMAKE_CURRENT_BINARY_DIR}/catch2-generated")
  configure_file(
    "${GRANIT_CATCH2_DIR}/src/catch2/catch_user_config.hpp.in"
    "${granit_catch2_generated_dir}/catch2/catch_user_config.hpp"
  )

  add_library(granit_test_catch2 INTERFACE)
  target_include_directories(
    granit_test_catch2 SYSTEM INTERFACE
      "${granit_catch2_generated_dir}"
      "${GRANIT_CATCH2_DIR}"
      "${GRANIT_CATCH2_DIR}/src"
      "${GRANIT_CATCH2_DIR}/extras"
  )
  target_compile_features(granit_test_catch2 INTERFACE cxx_std_20)
  if(NOT TARGET Catch2::Catch2)
    add_library(Catch2::Catch2 ALIAS granit_test_catch2)
  endif()

  add_library(
    granit_test_catch2_with_main STATIC "${GRANIT_CATCH2_DIR}/extras/catch_amalgamated.cpp"
  )
  target_compile_features(granit_test_catch2_with_main PUBLIC cxx_std_20)
  target_link_libraries(granit_test_catch2_with_main PUBLIC granit_test_catch2)
  if(NOT TARGET Catch2::Catch2WithMain)
    add_library(Catch2::Catch2WithMain ALIAS granit_test_catch2_with_main)
  endif()
  set_target_properties(granit_test_catch2_with_main PROPERTIES FOLDER "ThirdParty/Catch2")
  message(STATUS "Granit Catch2 3.15.0: ${GRANIT_CATCH2_DIR}")
endfunction()
