# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

set(GRANIT_TEST_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME granit.tooling.validation_runner COMMAND "${CMAKE_COMMAND}"
  "-DGRANIT_SOURCE_DIR=${PROJECT_SOURCE_DIR}" "-DGRANIT_BINARY_DIR=${CMAKE_BINARY_DIR}"
  -P "${PROJECT_SOURCE_DIR}/tests/cmake/check_validation_runner.cmake")
set_tests_properties(granit.tooling.validation_runner PROPERTIES LABELS "unit;tooling" TIMEOUT 60)

add_test(
  NAME granit.cmake.target_folders
  COMMAND
    "${CMAKE_COMMAND}"
    "-DGRANIT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    "-DGRANIT_BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/target-folders"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/check_target_folders.cmake"
)
set_property(TEST granit.cmake.target_folders APPEND PROPERTY LABELS "unit;tooling")

add_subdirectory(core)
add_subdirectory(window)

add_test(
  NAME granit.contracts.api_stability
  COMMAND
    "${CMAKE_COMMAND}"
    "-DGRANIT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/check_api_stability.cmake"
)
set_property(TEST granit.contracts.api_stability APPEND PROPERTY LABELS unit contract)

add_test(
  NAME granit.ci.dependency_source_cache
  COMMAND
    "${CMAKE_COMMAND}"
    "-DGRANIT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    "-DGRANIT_BINARY_DIR=${CMAKE_BINARY_DIR}"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/check_dependency_source_cache.cmake"
)
set_property(TEST granit.ci.dependency_source_cache APPEND PROPERTY LABELS unit dependency)

if(NOT GRANIT_HAS_NATIVE_WINDOW)
  add_subdirectory(web)
  return()
endif()

add_subdirectory(asset_tools)
add_subdirectory(support)

add_executable(granit_frame_trace_validator support/frame_trace_validator.cpp)
target_compile_features(granit_frame_trace_validator PRIVATE cxx_std_20)
granit_target_compile_warnings(granit_frame_trace_validator)
granit_target_output_directories(granit_frame_trace_validator)
add_test(
  NAME granit.core.frame_trace_validator
  COMMAND
    "${CMAKE_COMMAND}"
    "-DGRANIT_TRACE_VALIDATOR_BINARY=$<TARGET_FILE:granit_frame_trace_validator>"
    "-DGRANIT_OUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/frame-trace-validator"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/check_frame_trace_validator.cmake"
)
set_property(TEST granit.core.frame_trace_validator APPEND PROPERTY LABELS unit diagnostics)
add_subdirectory(contracts/headers)
add_subdirectory(contracts/behavior)
add_subdirectory(backend)
add_subdirectory(render_graph)
add_subdirectory(math)
add_subdirectory(scene)
add_subdirectory(integrations)
add_subdirectory(lighting)
add_subdirectory(window/integration)
add_subdirectory(pipeline)
add_subdirectory(material)
add_subdirectory(renderer)
add_subdirectory(contracts/abi)
add_subdirectory(packaging)

add_subdirectory(smoke)

add_test(
  NAME granit.documentation.links
  COMMAND
    "${CMAKE_COMMAND}"
    "-DGRANIT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/check_documentation.cmake"
)

add_test(
  NAME granit.documentation.release
  COMMAND "${CMAKE_COMMAND}" -P "${PROJECT_SOURCE_DIR}/tests/cmake/check_release_docs.cmake"
)

add_test(
  NAME granit.ci.shader_toolchain_contract
  COMMAND
    "${CMAKE_COMMAND}"
    "-DGRANIT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/check_ci_workflows.cmake"
)

set_property(
  TEST granit.documentation.links granit.documentation.release granit.ci.shader_toolchain_contract
  APPEND PROPERTY LABELS unit
)
