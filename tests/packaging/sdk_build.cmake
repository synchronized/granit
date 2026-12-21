# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 记录本轮配置的解析结果。普通父工程和本地替代源码没有可证明的发布 pin。
function(granit_sdk_build)
  set(path "${CMAKE_BINARY_DIR}/sdk-build.json")
  get_property(build_sha GLOBAL PROPERTY GRANIT_BUILD_ARCHIVE_SHA256)
  if(NOT granit_selected_SHA256 OR NOT build_sha OR NOT CAORS_PROFILING_BACKEND STREQUAL "NONE")
    file(WRITE "${path}" "{}")
    return()
  endif()
  include("${root}/cmake/granit_version.cmake")
  get_property(build_version GLOBAL PROPERTY CAORS_BUILD_VERSION)
  set(deps caors glm)
  if(backend STREQUAL "VULKAN")
    list(APPEND deps volk Vulkan-Headers SPIRV-Headers SPIRV-Reflect)
  endif()
  set(pins [=["caors-build": {"version":"@build_version@", "sha256":"@build_sha@"}]=])
  string(CONFIGURE "${pins}" pins @ONLY)
  foreach(dep IN LISTS deps)
    caors_resolve_dependency("${dep}" PREFIX pin)
    string(APPEND pins ",\n    \"${dep}\": "
      "{\"version\":\"${pin_VERSION}\", \"sha256\":\"${pin_SHA256}\"}")
  endforeach()
  set(arch "${granit_platform_ARCH}")
  set(abi "itanium-elf")
  if(granit_platform_SYSTEM STREQUAL "Windows")
    set(abi "msvc")
  elseif(granit_platform_SYSTEM STREQUAL "Emscripten")
    set(abi "emscripten")
    math(EXPR bits "${CMAKE_SIZEOF_VOID_P} * 8")
    set(arch "wasm${bits}")
  endif()
  string(CONFIGURE [=[{
  "version":"@GRANIT_PROJECT_VERSION@", "system":"@granit_platform_SYSTEM@", "arch":"@arch@",
  "compiler":"@gpu_cxx_ID@", "compiler_version":"@gpu_cxx_VERSION@",
  "generator":"@CMAKE_GENERATOR@", "abi":"@abi@",
  "pointer_bytes":@CMAKE_SIZEOF_VOID_P@, "backend":"@backend@", "linkage":"@linkage@",
  "dependencies":{@pins@}
}]=] data @ONLY)
  file(WRITE "${path}" "${data}")
endfunction()
granit_sdk_build()
