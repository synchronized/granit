# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/Granit")
install(FILES LICENSE DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/Granit")
install(FILES "${root}/cmake/granit_imgui.cmake"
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
