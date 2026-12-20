# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 用户关闭 BUILD_TESTING 时不会加载或下载任何测试依赖。
include("${root}/cmake/dependencies/catch2.cmake")
granit_prepare_gpu_catch2()

add_executable(granit_gpu_contract
  ../render_graph/definition_test.cpp ../render_graph/compile_test.cpp "${root}/src/render_graph/graph.cpp"
  "${root}/src/render_graph/ranges.cpp" "${root}/src/render_graph/compile.cpp"
  "${root}/src/render_graph/recording.cpp" "${root}/src/render_graph/execution.cpp"
  "${root}/src/rendering/geometry.cpp" "${root}/src/rendering/material.cpp"
  "${root}/src/rendering/draw.cpp" "${root}/src/rendering/scene.cpp"
  "${root}/src/rendering/view.cpp" ../rendering/scene_test.cpp
  "${root}/src/standard/material/surface.cpp" ../standard/material/surface_test.cpp
  "${root}/src/standard/environment/environment.cpp" ../standard/environment/environment_test.cpp
  "${root}/src/standard/shadow/shadow_cache.cpp"
  "${root}/src/standard/shadow/shadow.cpp" ../standard/shadow/shadow_test.cpp
  "${root}/src/standard/post/post.cpp"
  "${root}/src/standard/picking/picking.cpp"
  "${root}/src/standard/debug/debug_world.cpp"
  "${root}/src/standard/debug/debug_draw.cpp"
  "${root}/src/standard/text/text.cpp"
  "${root}/src/standard/canvas/canvas.cpp" ../standard/canvas/canvas_test.cpp
  "${root}/src/standard/lighting/lighting.cpp" ../standard/lighting/lighting_test.cpp
  "${root}/src/standard/forward/opaque.cpp"
  "${root}/src/standard/forward/renderer.cpp"
  "${root}/src/standard/forward/unlit.cpp" "${root}/src/rendering/pipeline.cpp" ../rendering/material_test.cpp
  core/shader_codec_test.cpp core/submission_test.cpp core/resource_test.cpp ../standard/image_regression_test.cpp
  mock/mock_backend_test.cpp mock/fault_test.cpp mock/diagnostics_test.cpp mock/lifecycle_test.cpp
  ${gpu_common_sources}
)
target_include_directories(granit_gpu_contract PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
function(granit_configure_gpu_test target)
  target_compile_definitions(${target} PRIVATE GRANIT_GPU_STATIC_DEFINE)
  target_include_directories(${target} PRIVATE "${root}/include" "${generated}" "${root}/src/gpu")
  target_link_libraries(${target} PRIVATE granit_test_catch2_with_main
    caors::core caors::containers caors::platform)
  if(gpu_target_SYSTEM STREQUAL "Windows" AND caors_linkage STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET ${target} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
      copy_if_different "$<TARGET_FILE:${granit_caors_runtime}>" "$<TARGET_FILE_DIR:${target}>")
  endif()
  target_compile_features(${target} PRIVATE cxx_std_20)
  caors_target_warnings(${target} LEVEL STRICT WARNINGS_AS_ERRORS ON)
endfunction()

granit_configure_gpu_test(granit_gpu_contract)
target_link_libraries(granit_gpu_contract PRIVATE caors::diagnostics caors::math caors::async)
# 源码依赖与安装包一样按外部头处理，契约测试自身仍启用严格警告。
target_include_directories(granit_gpu_contract SYSTEM PRIVATE
  "$<TARGET_PROPERTY:caors::diagnostics,INTERFACE_INCLUDE_DIRECTORIES>")
add_test(NAME granit.gpu.submission COMMAND granit_gpu_contract "~[mock]~[fault]~[diagnostics]~[resource]~[lifecycle]~[graph]")
add_test(NAME granit.render_graph.definition COMMAND granit_gpu_contract "[graph]")
add_test(NAME granit.gpu.mock COMMAND granit_gpu_contract "[mock]")
add_test(NAME granit.gpu.fault COMMAND granit_gpu_contract "[fault]")
add_test(NAME granit.gpu.diagnostics COMMAND granit_gpu_contract "[diagnostics]")
add_test(NAME granit.gpu.resource COMMAND granit_gpu_contract "[resource]")
add_test(NAME granit.gpu.lifecycle COMMAND granit_gpu_contract "[lifecycle]")

set_tests_properties(granit.gpu.submission granit.render_graph.definition granit.gpu.mock
  granit.gpu.fault granit.gpu.diagnostics granit.gpu.resource granit.gpu.lifecycle
  PROPERTIES LABELS unit)

# 与模拟设备分开链接，只替换 Vulkan 函数表，复用生产交换链和视图实现。
if(backend STREQUAL "VULKAN")
  add_executable(granit_vulkan_retirement backends/vulkan_retirement.cpp
    "${root}/src/gpu/backends/vulkan/device.cpp"
    "${root}/src/gpu/backends/vulkan/swapchain.cpp"
    "${root}/src/gpu/backends/vulkan/resources.cpp")
  granit_configure_gpu_test(granit_vulkan_retirement)
  target_include_directories(granit_vulkan_retirement SYSTEM PRIVATE "${volk}")
  target_include_directories(granit_vulkan_retirement PRIVATE "${vulkan_headers}/include")
  target_link_libraries(granit_vulkan_retirement PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
  add_test(NAME granit.gpu.vulkan.retirement COMMAND granit_vulkan_retirement)
  set_tests_properties(granit.gpu.vulkan.retirement PROPERTIES LABELS unit TIMEOUT 20)
endif()

# 内部生产者仅在静态验证程序中使用，不向动态库增加测试导出。
if(linkage STREQUAL "STATIC")
  add_executable(granit_gpu_progress backends/progress.cpp)
  target_link_libraries(granit_gpu_progress PRIVATE granit::gpu caors::platform)
  target_include_directories(granit_gpu_progress PRIVATE "${root}/src/gpu")
  caors_target_warnings(granit_gpu_progress LEVEL STRICT WARNINGS_AS_ERRORS ON)
  if(gpu_target_SYSTEM STREQUAL "Emscripten")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
      "${root}/tests/packaging/gpu/lifecycle.html")
    file(READ "${root}/tests/packaging/gpu/lifecycle.html" page)
    string(REPLACE "lifecycle.js" "granit_gpu_progress.js" page "${page}")
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/progress.html" CONTENT "${page}")
  elseif(GRANIT_GPU_TEST_LIVE)
    add_test(NAME granit.gpu.progress COMMAND granit_gpu_progress)
    set_tests_properties(granit.gpu.progress PROPERTIES TIMEOUT 45)
  endif()
endif()
