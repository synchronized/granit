# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)
project(granit_model_viewer LANGUAGES C CXX)
if(NOT TARGET granit::standard)
  find_package(Granit CONFIG REQUIRED COMPONENTS standard)
endif()
if(NOT COMMAND granit_resolve_imgui)
  set(deps "${CMAKE_CURRENT_LIST_DIR}/../../cmake/dependencies")
  include("${deps}/caors_build.cmake")
  granit_configure_build()
  include("${deps}/catalog.cmake")
  include("${deps}/integrations.cmake")
endif()
caors_detect_platform(PREFIX viewer_platform)
if(viewer_platform_SYSTEM STREQUAL "Emscripten")
  set(viewer_web ON)
endif()
granit_resolve_sdl3(sdl ALLOW_SOURCE)
if(NOT TARGET granit::imgui)
  if(NOT GRANIT_IMGUI_TARGET)
    granit_resolve_imgui(GRANIT_IMGUI_TARGET ALLOW_SOURCE)
  endif()
  granit_add_imgui_renderer("${GRANIT_IMGUI_TARGET}")
endif()
granit_declare_cgltf()
granit_declare_stb()
caors_cache_source(stb_src NAME stb MARKER stb_image.h)
option(GRANIT_VIEWER_HELMET "下载并使用多材质 FlightHelmet" ON)
set(GRANIT_VIEWER_HELMET_DIR "" CACHE PATH "已准备的 FlightHelmet 目录，包含 glTF 和 LICENSE.md")
if(GRANIT_VIEWER_HELMET)
  include(assets/helmet.cmake)
  granit_viewer_helmet(helmet)
endif()
caors_cache_source(cgltf_src NAME cgltf MARKER cgltf.h)
if(NOT TARGET caors::profiling OR NOT TARGET caors::async)
  find_package(caors CONFIG REQUIRED COMPONENTS profiling async)
endif()

if(GRANIT_STANDARD_SHADER_HEADER)
  # 切换预生成头和自动构建时不能覆盖另一条路径的增量输出。
  set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/provided")
  configure_file("${GRANIT_STANDARD_SHADER_HEADER}" "${shader_dir}/standard.h" COPYONLY)
else()
  set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/generated")
  set(shader_target vulkan)
  set(extra_tools "")
  if(viewer_web)
    set(shader_target webgpu)
    find_program(viewer_tint tint REQUIRED NO_CMAKE_FIND_ROOT_PATH)
    list(APPEND extra_tools "${viewer_tint}")
  endif()
  find_program(spirv_val spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED NO_CMAKE_FIND_ROOT_PATH)
  if(NOT TARGET granit_shader_compiler)
    find_program(granit_shader_compiler granit_shader_compiler REQUIRED NO_CMAKE_FIND_ROOT_PATH)
    add_executable(granit_shader_compiler IMPORTED)
    set_property(TARGET granit_shader_compiler PROPERTY IMPORTED_LOCATION "${granit_shader_compiler}")
  endif()
  set(headers "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
  file(GLOB sources CONFIGURE_DEPENDS "${headers}/granit/standard/slang/*.slang*")
  add_custom_command(OUTPUT "${shader_dir}/standard.h"
    BYPRODUCTS "${shader_dir}/standard.grshlib"
    COMMAND granit_shader_compiler standard --features forward-renderer,base-color,pbr,post,canvas
      --target ${shader_target} "${headers}"
      "${shader_dir}/standard.grshlib" "${spirv_val}" ${extra_tools}
    COMMAND granit_shader_compiler embed "${shader_dir}/standard.grshlib" "${shader_dir}/standard.h"
    DEPENDS granit_shader_compiler ${sources} "${spirv_val}" ${extra_tools} VERBATIM)
endif()
add_custom_target(granit_viewer_shaders DEPENDS "${shader_dir}/standard.h")

# 示例自带模型和来源说明。单独更新资产时也要同步到对应配置的可执行目录。
set(sample "${CMAKE_CURRENT_SOURCE_DIR}/assets/Suzanne")
set(sample_dir "$<TARGET_FILE_DIR:granit_model_viewer>/assets/Suzanne")
add_custom_target(granit_viewer_assets
  COMMAND "${CMAKE_COMMAND}" -E make_directory "${sample_dir}"
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${sample}/Suzanne.gltf" "${sample}/Suzanne.bin" "${sample}/Suzanne_BaseColor.png"
    "${sample}/Suzanne_MetallicRoughness.png" "${sample}/README.md" "${sample_dir}"
  VERBATIM)

if(GRANIT_VIEWER_HELMET)
  add_custom_command(TARGET granit_viewer_assets POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
    copy_directory "${helmet}" "$<TARGET_FILE_DIR:granit_model_viewer>/assets/FlightHelmet")
endif()

# 加速 Debug 下后台大图解码与逐像素缩小，保留示例的调试信息。
caors_detect_compiler(PREFIX viewer_cxx LANGUAGE CXX)
if(viewer_cxx_FRONTEND_VARIANT STREQUAL "GNU")
  set_property(SOURCE image_decoder.cpp viewer_decoder.cpp APPEND PROPERTY
    COMPILE_OPTIONS "$<$<CONFIG:Debug>:-O2>")
endif()

function(granit_add_viewer target entry)
  add_executable(${target} "${entry}" model.cpp image_decoder.cpp)
  if(viewer_web)
    target_sources(${target} PRIVATE ../common/io/web.cpp)
  else()
    target_sources(${target} PRIVATE ../common/io/native.cpp)
  endif()
  caors_add_compute_module(viewer_decoder HOST ${target} SOURCES viewer_decoder.cpp)
  target_include_directories(${target} SYSTEM PRIVATE "${cgltf_src}" "${stb_src}")
  if(GRANIT_VIEWER_HELMET)
    target_compile_definitions(${target} PRIVATE GRANIT_VIEWER_HELMET=1)
  endif()
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${shader_dir}")
  target_link_libraries(${target} PRIVATE granit::imgui ${sdl} caors::profiling caors::async)
  caors_target_warnings(${target} LEVEL STRICT WARNINGS_AS_ERRORS ON)
  add_dependencies(${target} granit_viewer_assets granit_viewer_shaders)
  if(viewer_platform_SYSTEM STREQUAL "Windows")
    get_target_property(ui granit::imgui GRANIT_IMGUI_TARGET)
    foreach(lib IN ITEMS granit::gpu caors_runtime::caors caors::caors Tracy::TracyClient
        ${sdl} SDL3::SDL3-shared ${ui})
      if(TARGET ${lib})
        get_target_property(kind ${lib} TYPE)
        if(kind STREQUAL "SHARED_LIBRARY")
          add_custom_command(TARGET ${target} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E
            copy_if_different "$<TARGET_FILE:${lib}>" "$<TARGET_FILE_DIR:${target}>")
        endif()
      endif()
    endforeach()
  endif()
endfunction()

granit_add_viewer(granit_model_viewer main.cpp)
if(NOT viewer_web)
  granit_use_cli11(granit_model_viewer)
endif()
if(viewer_web)
  target_sources(viewer_decoder PRIVATE image_decoder.cpp)
  target_include_directories(viewer_decoder SYSTEM PRIVATE "${stb_src}")
  caors_target_warnings(viewer_decoder LEVEL STRICT WARNINGS_AS_ERRORS ON)
  set(web_target granit_model_viewer)
  target_compile_options(${web_target} PRIVATE -fexceptions)
  target_link_options(${web_target} PRIVATE -fexceptions -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=67108864 -sSTACK_SIZE=2097152
    "SHELL:--preload-file '${sample}/Suzanne.gltf@/assets/Suzanne/Suzanne.gltf'"
    "SHELL:--preload-file '${sample}/Suzanne.bin@/assets/Suzanne/Suzanne.bin'")
  if(GRANIT_VIEWER_HELMET)
    target_link_options(${web_target} PRIVATE
      "SHELL:--preload-file '${helmet}/glTF/FlightHelmet.gltf@/assets/FlightHelmet/glTF/FlightHelmet.gltf'"
      "SHELL:--preload-file '${helmet}/glTF/FlightHelmet.bin@/assets/FlightHelmet/glTF/FlightHelmet.bin'")
  endif()
  set(GRANIT_VIEWER_HDR "" CACHE FILEPATH "浏览器示例使用的等距柱状 Radiance HDR 环境图")
  if(GRANIT_VIEWER_HDR)
    target_link_options(${web_target} PRIVATE "SHELL:--preload-file '${GRANIT_VIEWER_HDR}@/sky.hdr'")
    target_compile_definitions(${web_target} PRIVATE GRANIT_VIEWER_HDR=1)
    set_property(TARGET ${web_target} APPEND PROPERTY LINK_DEPENDS "${GRANIT_VIEWER_HDR}")
  endif()
  file(GENERATE OUTPUT "$<TARGET_FILE_DIR:${web_target}>/index.html"
    INPUT "${CMAKE_CURRENT_SOURCE_DIR}/index.html")
  file(GLOB_RECURSE inputs CONFIGURE_DEPENDS "${sample}/*")
  if(GRANIT_VIEWER_HELMET)
    file(GLOB_RECURSE helmet_files CONFIGURE_DEPENDS "${helmet}/*")
    list(APPEND inputs ${helmet_files})
  endif()
  set_property(TARGET ${web_target} APPEND PROPERTY LINK_DEPENDS ${inputs})
  if(BUILD_TESTING AND TARGET granit_viewer_host)
    include(tests/web_host.cmake)
  endif()
elseif(BUILD_TESTING)
  enable_testing()
  include(tests/checks.cmake)
endif()
