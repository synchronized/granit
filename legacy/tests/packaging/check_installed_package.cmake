# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

if(NOT DEFINED GRANIT_SOURCE_DIR OR NOT DEFINED GRANIT_INSTALL_PREFIX OR
   NOT DEFINED GRANIT_TEST_BINARY_DIR)
  message(FATAL_ERROR "必须提供 GRANIT_SOURCE_DIR、GRANIT_INSTALL_PREFIX 和 GRANIT_TEST_BINARY_DIR")
endif()

if(NOT DEFINED GRANIT_TEST_CONFIGURATION)
  set(GRANIT_TEST_CONFIGURATION Release)
endif()

# 读取工程版本的唯一来源，派生当前版本与下一 minor。
include("${GRANIT_SOURCE_DIR}/cmake/granit_version.cmake")
set(granit_current_minor "${GRANIT_PROJECT_COMPAT_VERSION}")
set(granit_current_version "${GRANIT_PROJECT_VERSION}")
math(EXPR granit_next_minor_number "${GRANIT_PROJECT_VERSION_MINOR} + 1")
set(granit_next_minor "${GRANIT_PROJECT_VERSION_MAJOR}.${granit_next_minor_number}")

function(granit_check_package name expected_success)
  execute_process(
    COMMAND
      "${CMAKE_COMMAND}"
      -S "${GRANIT_SOURCE_DIR}/legacy/tests/packaging/component_selection"
      -B "${GRANIT_TEST_BINARY_DIR}/${name}"
      "-DCMAKE_PREFIX_PATH=${GRANIT_INSTALL_PREFIX}"
      "-DCMAKE_BUILD_TYPE=${GRANIT_TEST_CONFIGURATION}"
      ${ARGN}
    RESULT_VARIABLE result
    OUTPUT_VARIABLE output
    ERROR_VARIABLE error
  )
  if(expected_success AND NOT result EQUAL 0)
    message(FATAL_ERROR "${name} 应配置成功，但返回 ${result}\n${output}\n${error}")
  endif()
  if(NOT expected_success AND result EQUAL 0)
    message(FATAL_ERROR "${name} 应配置失败，但意外成功")
  endif()
  if(expected_success)
    execute_process(
      COMMAND "${CMAKE_COMMAND}" --build "${GRANIT_TEST_BINARY_DIR}/${name}"
              --config "${GRANIT_TEST_CONFIGURATION}"
      RESULT_VARIABLE build_result
      OUTPUT_VARIABLE build_output
      ERROR_VARIABLE build_error
    )
    if(NOT build_result EQUAL 0)
      message(FATAL_ERROR
              "${name} 应构建成功，但返回 ${build_result}\n${build_output}\n${build_error}")
    endif()
  endif()
endfunction()

granit_check_package(core_only TRUE -DGRANIT_REQUEST_VERSION=${granit_current_minor})
granit_check_package(render_pipeline TRUE -DGRANIT_REQUEST_VERSION=${granit_current_minor}
                     -DGRANIT_REQUEST_COMPONENT=RenderPipeline)
granit_check_package(render_graph TRUE -DGRANIT_REQUEST_VERSION=${granit_current_minor}
                     -DGRANIT_REQUEST_COMPONENT=RenderGraph)
granit_check_package(window TRUE -DGRANIT_REQUEST_VERSION=${granit_current_minor}
                     -DGRANIT_REQUEST_COMPONENT=Window)
if(EXISTS "${GRANIT_INSTALL_PREFIX}/lib/cmake/granit/granitAssetToolsTargets.cmake")
  set(asset_tools_package_args
      -DGRANIT_REQUEST_VERSION=${granit_current_minor}
      -DGRANIT_REQUEST_COMPONENT=AssetTools
      "-DGRANIT_TEST_FIXTURE_DIR=${GRANIT_SOURCE_DIR}/legacy/tests/fixtures")
  if(DEFINED GRANIT_TEST_SHADER_TOOLCHAIN_ROOT AND
     NOT GRANIT_TEST_SHADER_TOOLCHAIN_ROOT STREQUAL "")
    list(APPEND asset_tools_package_args
         "-DGRANIT_TEST_SHADER_TOOLCHAIN_ROOT=${GRANIT_TEST_SHADER_TOOLCHAIN_ROOT}")
  endif()
  granit_check_package(asset_tools TRUE -DGRANIT_REQUEST_VERSION=${granit_current_minor}
                       ${asset_tools_package_args})
else()
  granit_check_package(asset_tools_unavailable FALSE -DGRANIT_REQUEST_VERSION=${granit_current_minor}
                       -DGRANIT_REQUEST_COMPONENT=AssetTools)
endif()
granit_check_package(older_0_7 FALSE -DGRANIT_REQUEST_VERSION=0.7)
granit_check_package(older_0_8 FALSE -DGRANIT_REQUEST_VERSION=0.8)
granit_check_package(older_0_9 FALSE -DGRANIT_REQUEST_VERSION=0.9)
granit_check_package(older_0_10 FALSE -DGRANIT_REQUEST_VERSION=0.10)
granit_check_package(older_0_6 FALSE -DGRANIT_REQUEST_VERSION=0.6)
granit_check_package(older_0_4 FALSE -DGRANIT_REQUEST_VERSION=0.4)
granit_check_package(older_0_1 FALSE -DGRANIT_REQUEST_VERSION=0.1)
granit_check_package(older_0_11 FALSE -DGRANIT_REQUEST_VERSION=0.11)
granit_check_package(older_0_12 FALSE -DGRANIT_REQUEST_VERSION=0.12)
granit_check_package(older_0_13 FALSE -DGRANIT_REQUEST_VERSION=0.13)
granit_check_package(older_0_14 FALSE -DGRANIT_REQUEST_VERSION=0.14)
granit_check_package(older_0_15 FALSE -DGRANIT_REQUEST_VERSION=0.15)
granit_check_package(older_0_16 FALSE -DGRANIT_REQUEST_VERSION=0.16)
granit_check_package(older_0_17 FALSE -DGRANIT_REQUEST_VERSION=0.17)
granit_check_package(older_0_18 FALSE -DGRANIT_REQUEST_VERSION=0.18)
granit_check_package(older_0_19 FALSE -DGRANIT_REQUEST_VERSION=0.19)
granit_check_package(older_0_20 FALSE -DGRANIT_REQUEST_VERSION=0.20)
granit_check_package(older_0_21 FALSE -DGRANIT_REQUEST_VERSION=0.21)
granit_check_package(older_0_22 FALSE -DGRANIT_REQUEST_VERSION=0.22)
granit_check_package(older_0_23 FALSE -DGRANIT_REQUEST_VERSION=0.23)
granit_check_package(older_0_24 FALSE -DGRANIT_REQUEST_VERSION=0.24)
granit_check_package(exact TRUE -DGRANIT_REQUEST_VERSION=${granit_current_version} -DGRANIT_REQUEST_EXACT=ON)
granit_check_package(newer_minor FALSE -DGRANIT_REQUEST_VERSION=${granit_next_minor})
granit_check_package(incompatible_major FALSE -DGRANIT_REQUEST_VERSION=1.0)
granit_check_package(unknown_component FALSE -DGRANIT_REQUEST_COMPONENT=Unknown)
granit_check_package(removed_input FALSE -DGRANIT_REQUEST_COMPONENT=Input)
granit_check_package(removed_shader_tools FALSE -DGRANIT_REQUEST_COMPONENT=ShaderTools)

set(standalone_quickstart_dir "${GRANIT_TEST_BINARY_DIR}/standalone-window-clear")
execute_process(
  COMMAND
    "${CMAKE_COMMAND}"
    -S "${GRANIT_SOURCE_DIR}/legacy/examples/standalone/window_clear"
    -B "${standalone_quickstart_dir}"
    "-DCMAKE_PREFIX_PATH=${GRANIT_INSTALL_PREFIX}"
    "-DCMAKE_BUILD_TYPE=${GRANIT_TEST_CONFIGURATION}"
  RESULT_VARIABLE standalone_configure_result
  OUTPUT_VARIABLE standalone_configure_output
  ERROR_VARIABLE standalone_configure_error
)
if(NOT standalone_configure_result EQUAL 0)
  message(FATAL_ERROR
          "安装 SDK Window Quickstart 配置失败：${standalone_configure_result}\n"
          "${standalone_configure_output}\n${standalone_configure_error}")
endif()
execute_process(
  COMMAND
    "${CMAKE_COMMAND}" --build "${standalone_quickstart_dir}"
    --config "${GRANIT_TEST_CONFIGURATION}"
  RESULT_VARIABLE standalone_build_result
  OUTPUT_VARIABLE standalone_build_output
  ERROR_VARIABLE standalone_build_error
)
if(NOT standalone_build_result EQUAL 0)
  message(FATAL_ERROR
          "安装 SDK Window Quickstart 构建失败：${standalone_build_result}\n"
          "${standalone_build_output}\n${standalone_build_error}")
endif()

set(standalone_triangle_dir "${GRANIT_TEST_BINARY_DIR}/standalone-triangle")
execute_process(
  COMMAND
    "${CMAKE_COMMAND}"
    -S "${GRANIT_SOURCE_DIR}/legacy/examples/standalone/triangle"
    -B "${standalone_triangle_dir}"
    "-DCMAKE_PREFIX_PATH=${GRANIT_INSTALL_PREFIX}"
    "-DCMAKE_BUILD_TYPE=${GRANIT_TEST_CONFIGURATION}"
  RESULT_VARIABLE triangle_configure_result
  OUTPUT_VARIABLE triangle_configure_output
  ERROR_VARIABLE triangle_configure_error
)
if(NOT triangle_configure_result EQUAL 0)
  message(FATAL_ERROR
          "安装 SDK Triangle 配置失败：${triangle_configure_result}\n"
          "${triangle_configure_output}\n${triangle_configure_error}")
endif()
execute_process(
  COMMAND
    "${CMAKE_COMMAND}" --build "${standalone_triangle_dir}"
    --config "${GRANIT_TEST_CONFIGURATION}"
  RESULT_VARIABLE triangle_build_result
  OUTPUT_VARIABLE triangle_build_output
  ERROR_VARIABLE triangle_build_error
)
if(NOT triangle_build_result EQUAL 0)
  message(FATAL_ERROR
          "安装 SDK Triangle 构建失败：${triangle_build_result}\n"
          "${triangle_build_output}\n${triangle_build_error}")
endif()

if(DEFINED GRANIT_TEST_SHADER_TOOLCHAIN_ROOT AND
   NOT GRANIT_TEST_SHADER_TOOLCHAIN_ROOT STREQUAL "" AND
   EXISTS "${GRANIT_INSTALL_PREFIX}/lib/cmake/granit/granitAssetToolsTargets.cmake")
  set(standalone_triangle_source_dir "${GRANIT_TEST_BINARY_DIR}/standalone-triangle-source")
  execute_process(
    COMMAND
      "${CMAKE_COMMAND}"
      -S "${GRANIT_SOURCE_DIR}/legacy/examples/standalone/triangle"
      -B "${standalone_triangle_source_dir}"
      "-DCMAKE_PREFIX_PATH=${GRANIT_INSTALL_PREFIX}"
      "-DCMAKE_BUILD_TYPE=${GRANIT_TEST_CONFIGURATION}"
      -DGRANIT_TRIANGLE_REBUILD_SHADERS=ON
      "-DGRANIT_SHADER_TOOLCHAIN_ROOT=${GRANIT_TEST_SHADER_TOOLCHAIN_ROOT}"
      -DGRANIT_SHADER_TOOLCHAIN_MODE=system
    RESULT_VARIABLE source_configure_result
    OUTPUT_VARIABLE source_configure_output
    ERROR_VARIABLE source_configure_error
  )
  if(NOT source_configure_result EQUAL 0)
    message(FATAL_ERROR
            "安装 SDK HLSL Triangle 配置失败：${source_configure_result}\n"
            "${source_configure_output}\n${source_configure_error}")
  endif()
  execute_process(
    COMMAND
      "${CMAKE_COMMAND}" --build "${standalone_triangle_source_dir}"
      --config "${GRANIT_TEST_CONFIGURATION}"
    RESULT_VARIABLE source_build_result
    OUTPUT_VARIABLE source_build_output
    ERROR_VARIABLE source_build_error
  )
  if(NOT source_build_result EQUAL 0)
    message(FATAL_ERROR
            "安装 SDK HLSL Triangle 构建失败：${source_build_result}\n"
            "${source_build_output}\n${source_build_error}")
  endif()
endif()

message(STATUS
        "安装包检查通过：component、版本选择、Window Quickstart 与 Triangle 均符合预期")
