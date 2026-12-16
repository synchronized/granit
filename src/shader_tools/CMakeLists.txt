# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_shader_tools LANGUAGES C CXX)
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
if(PROJECT_IS_TOP_LEVEL)
  include(CTest)
endif()
get_filename_component(root "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
include("../../cmake/dependencies/granit.cmake")
include("${root}/cmake/toolchain/granit_shader_toolchain.cmake")
granit_find_shader_toolchain()
if(NOT GRANIT_DXC_EXECUTABLE OR NOT GRANIT_SHADER_TOOLCHAIN_ROOT)
  message(FATAL_ERROR "宿主编译需要 DXC")
endif()
find_path(dxc_headers dxcapi.h HINTS "$ENV{VULKAN_SDK}/Include/dxc" PATH_SUFFIXES dxc REQUIRED)
find_library(GRANIT_DXC_LIBRARY dxcompiler HINTS "${GRANIT_SHADER_TOOLCHAIN_ROOT}/lib"
  "$ENV{VULKAN_SDK}/Lib" REQUIRED)
add_library(GranitShaderTools::dxc UNKNOWN IMPORTED)
set_target_properties(GranitShaderTools::dxc PROPERTIES IMPORTED_LOCATION "${GRANIT_DXC_LIBRARY}")
set(reflect "${root}/3rd/spirv-reflect-1.4.350.0")
add_library(granit_shader_reflect OBJECT "${reflect}/spirv_reflect.c")
add_library(granit_shader_tools STATIC compiler.cpp definition.cpp reflection.cpp
  $<TARGET_OBJECTS:granit_shader_reflect>)
foreach(t IN ITEMS granit_shader_reflect granit_shader_tools)
  target_compile_definitions(${t} PRIVATE SPIRV_REFLECT_USE_SYSTEM_SPIRV_H)
  target_include_directories(${t} SYSTEM PRIVATE "${reflect}" "${root}/3rd/spirv-headers-1.4.350.0/include")
endforeach()
add_library(granit::shader_tools ALIAS granit_shader_tools)
target_compile_features(granit_shader_tools PUBLIC cxx_std_20)
set_target_properties(granit_shader_tools PROPERTIES EXPORT_NAME shader_tools)
target_sources(granit_shader_tools PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES "${root}/include/granit/shader_tools/compiler.h")
target_include_directories(granit_shader_tools SYSTEM PRIVATE "${dxc_headers}")
target_link_libraries(granit_shader_tools PUBLIC caors::base PRIVATE GranitShaderTools::dxc)
caors_target_warnings(granit_shader_tools LEVEL STRICT WARNINGS_AS_ERRORS ON)
install(TARGETS granit_shader_tools EXPORT GranitShaderTools FILE_SET HEADERS)
install(FILES translate.py DESTINATION "${CMAKE_INSTALL_DATADIR}/GranitShaderTools")
install(FILES "${reflect}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/GranitShaderTools/spirv-reflect")
install(FILES "${root}/3rd/spirv-headers-1.4.350.0/LICENSE"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/GranitShaderTools/spirv-headers")
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/GranitShaderTools")
configure_package_config_file(GranitShaderToolsConfig.cmake.in
  "${CMAKE_CURRENT_BINARY_DIR}/GranitShaderToolsConfig.cmake"
  INSTALL_DESTINATION "${package_dir}" PATH_VARS CMAKE_INSTALL_DATADIR)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/GranitShaderToolsConfig.cmake" DESTINATION "${package_dir}")
install(EXPORT GranitShaderTools NAMESPACE granit:: FILE GranitShaderToolsTargets.cmake
  DESTINATION "${package_dir}")
if((PROJECT_IS_TOP_LEVEL OR granit_root_top_level) AND BUILD_TESTING)
  set(GRANIT_TRANSLATE_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/translate.py")
  add_subdirectory("${root}/tests/shader_tools" tests)
endif()
