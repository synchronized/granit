# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)

# CI 显式准备匹配目标的 Caors SDK。普通配置与下游消费不触发依赖构建。
include("${CMAKE_CURRENT_LIST_DIR}/../src/gpu/caors_pin.cmake")
get_filename_component(repo "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
if(NOT preset MATCHES "^(windows-(msvc|clang)|linux-(clang|gcc))(-static)?-release$"
   AND NOT preset STREQUAL "emscripten-release")
  message(FATAL_ERROR "需要支持的 Release preset")
endif()
set(work "${repo}/build/ci-deps/${preset}")
set(package "caors-${granit_caors_version}")
set(archive "${work}/${package}.tar.gz")
file(MAKE_DIRECTORY "${work}")
if(NOT EXISTS "${archive}")
  file(DOWNLOAD
    "https://github.com/synchronized/caors-core/releases/download/v${granit_caors_version}/${package}.tar.gz"
    "${archive}.part" EXPECTED_HASH SHA256=${granit_caors_sha256} TLS_VERIFY ON TIMEOUT 300)
  file(RENAME "${archive}.part" "${archive}")
endif()
file(SHA256 "${archive}" actual)
if(NOT actual STREQUAL granit_caors_sha256)
  message(FATAL_ERROR "Caors 归档校验失败：${archive}")
endif()
file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${work}")
set(linkage SHARED)
if(preset MATCHES "-static-|^emscripten")
  set(linkage STATIC)
endif()
if(preset MATCHES "^emscripten")
  set(target "-DCMAKE_TOOLCHAIN_FILE=$ENV{EMSDK}/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake")
elseif(preset MATCHES "-clang-")
  set(target -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++)
elseif(preset MATCHES "-gcc-")
  set(target -DCMAKE_C_COMPILER=gcc -DCMAKE_CXX_COMPILER=g++)
else()
  set(target -DCMAKE_C_COMPILER=cl -DCMAKE_CXX_COMPILER=cl)
endif()
function(run)
  execute_process(COMMAND ${ARGV} WORKING_DIRECTORY "${repo}" COMMAND_ERROR_IS_FATAL ANY)
endfunction()
run("${CMAKE_COMMAND}" -S "${work}/${package}" -B "${work}/build" -G Ninja ${target}
  -DCMAKE_BUILD_TYPE=Release -DCAORS_BUILD_TESTING=OFF -DCAORS_BUILD_EXAMPLES=OFF
  "-DCAORS_LIBRARY_TYPE=${linkage}" "-DCMAKE_INSTALL_PREFIX=${work}/sdk"
  -DCMAKE_INSTALL_LIBDIR=lib "-DCAORS_DEPENDENCY_SOURCE_CACHE_DIR=${repo}/vendor/cache")
run("${CMAKE_COMMAND}" --build "${work}/build" --target install)
run("${CMAKE_COMMAND}" --preset "${preset}" "-Dcaors_DIR=${work}/sdk/lib/cmake/caors"
  "-DCaorsBuild_DIR=${work}/sdk/lib/cmake/CaorsBuild" -DBUILD_TESTING=ON)
run("${CMAKE_COMMAND}" --build --preset "${preset}")
run("${CMAKE_CTEST_COMMAND}" --preset "${preset}" --no-tests=error --output-on-failure)
