# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

if(NOT PROJECT_NAME STREQUAL "granit")
  message(FATAL_ERROR "请配置 Granit 根目录并启用 GRANIT_BUILD_SHADER_TOOLS")
endif()

add_library(granit_shader_tools STATIC
  targets/target.cpp targets/spirv.cpp targets/wgsl.cpp
  library.cpp artifact.cpp encode.cpp compiler.cpp cache.cpp program.cpp definition.cpp reflection.cpp)
if(NOT GRANIT_BUILD_RUNTIME)
  target_sources(granit_shader_tools PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
    FILES ${granit_shader_headers})
endif()
granit_use_spirv(granit_shader_tools GranitShaderTools)
add_library(granit::shader_tools ALIAS granit_shader_tools)
target_compile_features(granit_shader_tools PUBLIC cxx_std_20)
set_target_properties(granit_shader_tools PROPERTIES EXPORT_NAME shader_tools)
target_sources(granit_shader_tools PUBLIC FILE_SET HEADERS BASE_DIRS "${root}/include"
  FILES "${root}/include/granit/shader_tools/compiler.h"
        "${root}/include/granit/shader_tools/definition.h"
        "${root}/include/granit/shader_tools/program.h"
        "${root}/include/granit/shader_tools/target.h"
        "${root}/include/granit/shader_tools/variant.h"
        "${root}/include/granit/shader_tools/reflection.h"
        "${root}/include/granit/shader_tools/cache.h"
        "${root}/include/granit/shader_tools/artifact.h"
        "${root}/include/granit/shader_tools/library.h"
        "${root}/include/granit/shader_tools/source.h")
target_link_libraries(granit_shader_tools PUBLIC caors::base caors::identity caors::containers PRIVATE slang::slang)
caors_target_warnings(granit_shader_tools LEVEL STRICT WARNINGS_AS_ERRORS ON)
install(TARGETS granit_shader_tools EXPORT GranitShaderTools FILE_SET HEADERS)
install(FILES validate.py DESTINATION "${CMAKE_INSTALL_DATADIR}/GranitShaderTools")

caors_set_target_folder(granit_shader_tools "Granit")
