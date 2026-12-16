# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_web_consumer LANGUAGES C CXX)

set_property(DIRECTORY APPEND PROPERTY LABELS browser package)

if(NOT EMSCRIPTEN)
  message(FATAL_ERROR "浏览器消费端测试需要 Emscripten 工具链")
endif()

get_filename_component(repository_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../../.." ABSOLUTE)
include(CTest)
include("${repository_dir}/cmake/granit_version.cmake")

# 这是独立消费端，不会继承根项目的依赖选项；测试框架固定复用仓库锁定缓存，
# 避免浏览器交叉编译时依赖开发机或网络环境。
set(GRANIT_DEPENDENCY_POLICY "download")
set(GRANIT_DEPENDENCY_OFFLINE ON)
set(GRANIT_DEPENDENCY_SOURCE_CACHE_DIR "${repository_dir}/vendor/cache")

find_package(
  granit ${GRANIT_PROJECT_COMPAT_VERSION} CONFIG REQUIRED COMPONENTS RenderPipeline Window
)
if(NOT "${granit_VERSION}" VERSION_EQUAL "${GRANIT_PROJECT_VERSION}")
  message(FATAL_ERROR "Granit 包版本不符合预期: ${granit_VERSION}")
endif()
get_target_property(core_type granit::granit TYPE)
if(NOT core_type STREQUAL "STATIC_LIBRARY")
  message(FATAL_ERROR "浏览器安装包必须提供静态核心库")
endif()

# 源码仓库只提供测试辅助；Granit 目标必须来自安装包。
include("${repository_dir}/legacy/cmake/granit_utility.cmake")
include("${repository_dir}/legacy/cmake/granit_test_dependencies.cmake")
granit_prepare_unity_test_dependency()
add_executable(granit_web_pipeline_c_consumer pipeline_c_test.c)
target_compile_features(granit_web_pipeline_c_consumer PRIVATE c_std_11)
target_link_libraries(
  granit_web_pipeline_c_consumer PRIVATE granit::render_pipeline granit::window granit_test_unity
)
set_target_properties(granit_web_pipeline_c_consumer PROPERTIES LINKER_LANGUAGE CXX)
granit_target_compile_warnings(granit_web_pipeline_c_consumer)
add_test(NAME granit.web_consumer.pipeline COMMAND granit_web_pipeline_c_consumer)
