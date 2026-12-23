# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 两个独立 SDK 可以安装到不同前缀。按接口与实现内容识别布局库，防止混装。
set(layout_signature "${granit_caors_version}/${caors_linkage}")
# Web 与宿主静态库可能使用完全相同的源码和 Caors 链接方式，不能混用。
if(granit_platform_SYSTEM STREQUAL "Emscripten")
  string(APPEND layout_signature "/Emscripten/${CMAKE_SIZEOF_VOID_P}")
endif()
foreach(file IN ITEMS include/granit/rendering/material_layout.h
    include/granit/standard/material/surface_layout.h src/material_layout/surface_layout.cpp
    include/granit/gpu/vertex_layout.h include/granit/standard/forward/layout.h
    include/granit/gpu/shader/reflection.h include/granit/gpu/shader/binding.h
    src/material_layout/layout.cpp src/material_layout/layout.h src/shared/reflected_entry.h)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${root}/${file}")
  file(SHA256 "${root}/${file}" digest)
  string(APPEND layout_signature "/${digest}")
endforeach()
string(SHA256 layout_signature "${layout_signature}")
set_target_properties(granit_material_layout PROPERTIES
  GRANIT_LAYOUT_SIGNATURE "${layout_signature}" EXPORT_PROPERTIES GRANIT_LAYOUT_SIGNATURE)
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/GranitMaterialLayout")
configure_file("${CMAKE_CURRENT_LIST_DIR}/GranitMaterialLayoutConfig.cmake.in"
  GranitMaterialLayoutConfig.cmake @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/GranitMaterialLayoutConfig.cmake" DESTINATION "${package_dir}")
install(EXPORT GranitMaterialLayout NAMESPACE granit:: DESTINATION "${package_dir}"
  FILE GranitMaterialLayoutTargets.cmake)

if(GRANIT_BUILD_RUNTIME)
  set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/Granit")
  install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/Granit")
  install(FILES "${root}/cmake/granit_imgui.cmake"
    "${root}/cmake/granit_embed_shader_library.cmake"
    DESTINATION "${package_dir}")
  configure_file("${CMAKE_CURRENT_LIST_DIR}/GranitConfig.cmake.in" GranitConfig.cmake @ONLY)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/GranitConfig.cmake"
    DESTINATION "${package_dir}")
  install(EXPORT GranitStandard NAMESPACE granit:: FILE GranitStandardTargets.cmake
    DESTINATION "${package_dir}")
  install(EXPORT GranitRendering NAMESPACE granit:: FILE GranitRenderingTargets.cmake
    DESTINATION "${package_dir}")
  install(EXPORT Granit NAMESPACE granit:: FILE GranitGPUTargets.cmake
    DESTINATION "${package_dir}")
endif()

if(GRANIT_BUILD_SHADER_TOOLS)
  include(CMakePackageConfigHelpers)
  set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/GranitShaderTools")
  configure_package_config_file("${root}/cmake/packaging/GranitShaderToolsConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/GranitShaderToolsConfig.cmake"
    INSTALL_DESTINATION "${package_dir}" PATH_VARS CMAKE_INSTALL_DATADIR)
  install(FILES "${CMAKE_CURRENT_BINARY_DIR}/GranitShaderToolsConfig.cmake"
    DESTINATION "${package_dir}")
  install(EXPORT GranitShaderTools NAMESPACE granit:: FILE GranitShaderToolsTargets.cmake
    DESTINATION "${package_dir}")
endif()
