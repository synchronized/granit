# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

# 只把对象编入使用方，避免安装目标依赖第三方 CMake 工程。
function(granit_use_spirv target package)
  granit_declare_spirv()
  caors_cache_source(headers NAME SPIRV-Headers MARKER include/spirv/unified1/spirv.h)
  caors_cache_source(reflect NAME SPIRV-Reflect MARKER spirv_reflect.c)
  if(NOT TARGET granit_spirv_reflect)
    add_library(granit_spirv_reflect OBJECT "${reflect}/spirv_reflect.c")
    set_target_properties(granit_spirv_reflect PROPERTIES
      POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
    target_compile_definitions(granit_spirv_reflect PRIVATE SPIRV_REFLECT_USE_SYSTEM_SPIRV_H)
    target_include_directories(granit_spirv_reflect SYSTEM PRIVATE "${headers}/include")
  endif()
  target_sources(${target} PRIVATE $<TARGET_OBJECTS:granit_spirv_reflect>)
  target_compile_definitions(${target} PRIVATE SPIRV_REFLECT_USE_SYSTEM_SPIRV_H)
  target_include_directories(${target} SYSTEM PRIVATE "${reflect}" "${headers}/include")
  set(licenses "${CMAKE_INSTALL_DATADIR}/licenses/${package}")
  install(FILES "${reflect}/LICENSE" DESTINATION "${licenses}/spirv-reflect")
  install(FILES "${headers}/LICENSE" DESTINATION "${licenses}/spirv-headers")
endfunction()
