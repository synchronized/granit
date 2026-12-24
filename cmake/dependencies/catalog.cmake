# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 仅最外层锁定全局来源。作为子工程时只提供目录默认值。
caors_declare_dependency(Catch2 CACHE_NAME catch2
  ${granit_defaults} VERSION 3.15.0 ${granit_catch_range}
  URL "https://codeload.github.com/catchorg/Catch2/tar.gz/6ee0826dcae55ed1e06b2c5701981221e979e1e6"
  SHA256 1a89a8a42d387f8cd319b0c3ba94d9da02ce129c0e4f1b0b0aa35310f5397403)
caors_declare_dependency(glm ${granit_defaults} VERSION 1.0.3
  URL "https://codeload.github.com/g-truc/glm/tar.gz/8d1fd52e5ab5590e2c81768ace50c72bae28f2ed"
  SHA256 36eefbae41503e6822e8d9e1b4cc85c6a6621f17676f6258aaf0a64c2de0a09c)

# 两个 Vulkan 包必须与 device.h 的编译期检查一起升级。
function(granit_declare_vulkan)
  caors_declare_dependency(Vulkan-Headers ${granit_defaults} VERSION 1.4.350
    URL "https://codeload.github.com/KhronosGroup/Vulkan-Headers/tar.gz/refs/tags/v1.4.350"
    SHA256 6dd105e5cc7ddab6e7b611ae2c1872740d1727557cc8bf9daf13d6de1e4b3999)
  caors_declare_dependency(volk ${granit_defaults} VERSION 1.4.350
    URL "https://codeload.github.com/zeux/volk/tar.gz/refs/tags/1.4.350"
    SHA256 e47c6efe5294bb03729a976b385864bba5daf46ec60f0bdea11e1d1446345f9a)
endfunction()

function(granit_declare_spirv)
  set(base "https://codeload.github.com/KhronosGroup")
  caors_declare_dependency(SPIRV-Headers ${granit_defaults} VERSION 1.4.350.0
    URL "${base}/SPIRV-Headers/tar.gz/refs/tags/vulkan-sdk-1.4.350.0"
    SHA256 9905d9341f20388adb852c77dd982f2c4d539fd68e6c1f1bcebf034715f2d1d5)
  caors_declare_dependency(SPIRV-Reflect ${granit_defaults} VERSION 1.4.350.0
    URL "${base}/SPIRV-Reflect/tar.gz/refs/tags/vulkan-sdk-1.4.350.0"
    SHA256 c81ea49449d77189574ce0ff1374350533c283f41a9dd1b59f351c26961302b9)
endfunction()

# UI 集成只在宿主显式要求源码回退时登记，避免影响自定义分支。
function(granit_declare_sdl3)
  caors_declare_dependency(SDL3 ${granit_defaults} VERSION 3.4.10
    URL "https://codeload.github.com/libsdl-org/SDL/tar.gz/8e37db5e797b6167f3a00d697d816a684bd259c7"
    SHA256 85aa3f7b01e91d9a0b2e8079b065c594e579c43d53d5671c8f68b20074cc896e)
endfunction()

function(granit_declare_imgui)
  caors_declare_dependency(imgui ${granit_defaults} VERSION 1.92.9
    URL "https://codeload.github.com/ocornut/imgui/tar.gz/01380c579715e62fb9a8d6ec0502c4ea83bfde6e"
    SHA256 c7bc489afefa2461c40a84812118e6dff86e7eadfc4b7e2f851a8c94ade8910d)
endfunction()

# 只为查看器的静态网格读取引入，沿用仓库已审查的 MIT 版本。
function(granit_declare_cgltf)
  caors_declare_dependency(cgltf ${granit_defaults} VERSION 1.15
    URL "https://codeload.github.com/jkuhlmann/cgltf/tar.gz/360db1a95480fe102ae9c69b27c5d101167ff5ba"
    SHA256 445d135cf793232ae6a585ca1404e4ff28d4f4dbca070689034fe780370ac84a)
endfunction()

function(granit_declare_stb)
  caors_declare_dependency(stb ${granit_defaults} VERSION 2.30
    URL "https://codeload.github.com/nothings/stb/tar.gz/013ac3beddff3dbffafd5177e7972067cd2b5083"
    SHA256 b01aa93e1a968aed55f43e072c98ee401d2f20e897aabdb1a166c7166886ed11)
endfunction()

# 仅宿主命令行程序消费。父工程可以提供目标，或通过 CaorsBuild 统一锁定源码。
function(granit_use_cli11 target)
  if(TARGET CLI11::CLI11)
    target_link_libraries(${target} PRIVATE CLI11::CLI11)
    return()
  endif()
  caors_declare_dependency(CLI11 ${granit_defaults} VERSION 2.7.2
    URL "https://codeload.github.com/CLIUtils/CLI11/tar.gz/cbd58a3696887b34c70949aef21a71735a0c2ad5"
    SHA256 729e78cdd45a84aacd665c07566749487e2a9b86116cf059b8d513444d4ea1be)
  caors_cache_source(cli11 NAME CLI11 MARKER include/CLI/CLI.hpp)
  target_include_directories(${target} SYSTEM PRIVATE "${cli11}/include")
  add_custom_command(TARGET ${target} POST_BUILD COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${cli11}/LICENSE" "$<TARGET_FILE_DIR:${target}>/CLI11-LICENSE.txt" VERBATIM)
endfunction()
