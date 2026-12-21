# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 根工程与独立 src/gpu 入口共享编排，保留原构建目录与导出集合。
add_subdirectory("../render_graph" render_graph)
add_subdirectory("../rendering" rendering)
add_subdirectory("../standard" standard)
set(package_dir "${CMAKE_INSTALL_LIBDIR}/cmake/GranitGPU")
include("${root}/cmake/granit_imgui.cmake")
install(FILES "${root}/cmake/granit_imgui.cmake" DESTINATION "${package_dir}")
configure_file(GranitGPUConfig.cmake.in GranitGPUConfig.cmake @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/GranitGPUConfig.cmake" DESTINATION "${package_dir}")
install(EXPORT GranitStandard NAMESPACE granit:: FILE GranitStandardTargets.cmake DESTINATION "${package_dir}")
install(EXPORT GranitRendering NAMESPACE granit:: FILE GranitRenderingTargets.cmake DESTINATION "${package_dir}")
install(EXPORT GranitGPU NAMESPACE granit:: FILE GranitGPUTargets.cmake DESTINATION "${package_dir}")
