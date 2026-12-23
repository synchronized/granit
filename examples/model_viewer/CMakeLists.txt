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
option(GRANIT_VIEWER_HELMET "下载并使用多材质 FlightHelmet" OFF)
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
  configure_file("${GRANIT_STANDARD_SHADER_HEADER}" generated/standard.h COPYONLY)
else()
  find_program(spirv_val spirv-val HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)
  if(NOT TARGET granit_shader_compiler)
    find_program(granit_shader_compiler granit_shader_compiler REQUIRED)
    add_executable(granit_shader_compiler IMPORTED)
    set_property(TARGET granit_shader_compiler PROPERTY IMPORTED_LOCATION "${granit_shader_compiler}")
  endif()
  set(headers "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
  file(GLOB sources CONFIGURE_DEPENDS "${headers}/granit/standard/slang/*.slang*")
  add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/standard.h"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/generated/standard.grshlib"
    COMMAND granit_shader_compiler standard --target vulkan "${headers}"
      "${CMAKE_CURRENT_BINARY_DIR}/generated/standard.grshlib" "${spirv_val}"
    COMMAND granit_shader_compiler embed "${CMAKE_CURRENT_BINARY_DIR}/generated/standard.grshlib"
      "${CMAKE_CURRENT_BINARY_DIR}/generated/standard.h"
    DEPENDS granit_shader_compiler ${sources} "${spirv_val}" VERBATIM)
endif()
add_custom_target(granit_viewer_shaders DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/generated/standard.h")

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

function(granit_add_viewer target entry)
  add_executable(${target} "${entry}" model.cpp)
  target_include_directories(${target} SYSTEM PRIVATE "${cgltf_src}" "${stb_src}")
  if(GRANIT_VIEWER_HELMET)
    target_compile_definitions(${target} PRIVATE GRANIT_VIEWER_HELMET=1)
  endif()
  target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}/generated")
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
if(BUILD_TESTING)
  enable_testing()
  include(tests/checks.cmake)
endif()
