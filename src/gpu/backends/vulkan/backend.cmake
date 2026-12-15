# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 仅检查目标模块的入口和资源，不引入宿主编译工具链。
enable_language(C)
set(reflect_dir "${root}/3rd/spirv-reflect-1.4.350.0")
set(spirv_dir "${root}/3rd/spirv-headers-1.4.350.0")
add_library(granit_gpu_reflect OBJECT "${reflect_dir}/spirv_reflect.c")
set_target_properties(granit_gpu_reflect PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
foreach(target IN ITEMS granit_gpu_reflect granit_gpu)
  target_compile_definitions(${target} PRIVATE SPIRV_REFLECT_USE_SYSTEM_SPIRV_H)
  target_include_directories(${target} SYSTEM PRIVATE "${reflect_dir}" "${spirv_dir}/include")
endforeach()
target_sources(granit_gpu PRIVATE
  "${CMAKE_CURRENT_LIST_DIR}/device.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/resources.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/swapchain.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/bindings.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/pipeline.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/driver_cache.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/command.cpp"
  $<TARGET_OBJECTS:granit_gpu_reflect>
)
install(FILES "${reflect_dir}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/GranitGPU/spirv-reflect")
install(FILES "${spirv_dir}/LICENSE" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/GranitGPU/spirv-headers")
target_include_directories(granit_gpu SYSTEM PRIVATE "${root}/3rd/volk-1.4.350")
find_package(Threads REQUIRED)
target_link_libraries(granit_gpu PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
target_include_directories(granit_gpu PRIVATE "${root}/3rd/Vulkan-Headers-1.4.350/include")
