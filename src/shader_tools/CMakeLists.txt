# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  project(granit_shader_tools LANGUAGES C CXX)
  include(GNUInstallDirs)
  include(CTest)
  get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
  include("${root}/cmake/dependencies/granit.cmake")
  include("${root}/cmake/dependencies/slang.cmake")
endif()
include(CMakePackageConfigHelpers)
if(NOT TARGET caors::identity)
  find_package(caors CONFIG REQUIRED COMPONENTS identity)
endif()
add_library(granit_shader_tools STATIC artifact.cpp encode.cpp compiler.cpp cache.cpp program.cpp definition.cpp reflection.cpp)
granit_use_spirv(granit_shader_tools GranitShaderTools)
add_library(granit::shader_tools ALIAS granit_shader_tools)
target_compile_features(granit_shader_tools PUBLIC cxx_std_20)
set_target_properties(granit_shader_tools PROPERTIES EXPORT_NAME shader_tools)
target_sources(granit_shader_tools PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES "${root}/include/granit/shader_tools/compiler.h"
        "${root}/include/granit/shader_tools/definition.h"
        "${root}/include/granit/shader_tools/program.h"
        "${root}/include/granit/shader_tools/variant.h"
        "${root}/include/granit/shader_tools/reflection.h"
        "${root}/include/granit/shader_tools/cache.h"
        "${root}/include/granit/shader_tools/artifact.h"
        "${root}/include/granit/shader_tools/source.h")
target_link_libraries(granit_shader_tools PUBLIC caors::base caors::identity PRIVATE slang::slang)
caors_target_warnings(granit_shader_tools LEVEL STRICT WARNINGS_AS_ERRORS ON)
install(TARGETS granit_shader_tools EXPORT GranitShaderTools FILE_SET HEADERS)
install(FILES validate.py DESTINATION "${CMAKE_INSTALL_DATADIR}/GranitShaderTools")
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/GranitShaderTools")
configure_package_config_file("${root}/cmake/packaging/GranitShaderToolsConfig.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/GranitShaderToolsConfig.cmake"
  INSTALL_DESTINATION "${package_dir}" PATH_VARS CMAKE_INSTALL_DATADIR)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/GranitShaderToolsConfig.cmake" DESTINATION "${package_dir}")
install(EXPORT GranitShaderTools NAMESPACE granit:: FILE GranitShaderToolsTargets.cmake
  DESTINATION "${package_dir}")
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
  add_subdirectory("${root}/tools" tools)
  if(BUILD_TESTING)
    set(GRANIT_VALIDATE_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/validate.py")
    add_subdirectory("${root}/tests/shader_tools" tests)
  endif()
endif()
