# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 仅检查目标模块的入口和资源，不引入宿主编译工具链。
enable_language(C)
granit_declare_vulkan()
caors_cache_source(vulkan_headers NAME Vulkan-Headers MARKER include/vulkan/vulkan_core.h)
caors_cache_source(volk NAME volk MARKER volk.h)
target_include_directories(granit_gpu SYSTEM PRIVATE "${volk}")
target_include_directories(granit_gpu PRIVATE "${vulkan_headers}/include")
granit_use_spirv(granit_gpu Granit)
set(gpu_licenses "${CMAKE_INSTALL_DATADIR}/licenses/Granit")
install(FILES "${volk}/LICENSE.md" DESTINATION "${gpu_licenses}/volk")
install(FILES "${vulkan_headers}/LICENSE.md" DESTINATION "${gpu_licenses}/vulkan-headers")
install(DIRECTORY "${vulkan_headers}/LICENSES" DESTINATION "${gpu_licenses}/vulkan-headers")
target_sources(granit_gpu PRIVATE
  "${CMAKE_CURRENT_LIST_DIR}/device.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/resources.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/swapchain.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/bindings.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/shader.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/pipeline.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/driver_cache.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/command.cpp"
)
find_package(Threads REQUIRED)
target_link_libraries(granit_gpu PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
