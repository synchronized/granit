# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)

# 在生产树不可见的另一台机器上复核同一候选。只移动本脚本新建的临时目录。
foreach(key IN ITEMS archive manifest digest preset work)
  if(NOT DEFINED ${key} OR "${${key}}" STREQUAL "")
    message(FATAL_ERROR "缺少 ${key}")
  endif()
endforeach()
cmake_path(ABSOLUTE_PATH work NORMALIZE)
if(EXISTS "${work}")
  message(FATAL_ERROR "隔离验收需要新目录：${work}")
endif()
function(run)
  execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()
find_program(python NAMES python python3 REQUIRED)
run("${python}" -I -S "${CMAKE_CURRENT_LIST_DIR}/../../scripts/release_assets.py"
  verify-sdk "${archive}" "${manifest}" "${preset}" "${digest}")
file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${work}/A")
file(RENAME "${work}/A" "${work}/B")
file(READ "${work}/B/sdk.json" record)
string(JSON backend GET "${record}" build backend)
string(JSON linkage GET "${record}" build linkage)
set(shared OFF)
if(linkage STREQUAL "SHARED")
  set(shared ON)
endif()
set(live ON)
set(flags)
if(backend STREQUAL "WEBGPU")
  if(NOT toolchain)
    message(FATAL_ERROR "Web 验收需要指定 Emscripten toolchain")
  endif()
  set(live OFF)
  list(APPEND flags "-DCMAKE_TOOLCHAIN_FILE=${toolchain}")
elseif(compiler)
  list(APPEND flags "-DCMAKE_CXX_COMPILER=${compiler}")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/deployment.cmake")
set(fixture "${CMAKE_CURRENT_LIST_DIR}/gpu")
set(client "${work}/fixture/tests/packaging/gpu")
copy_consumer_fixture()
set(dir "${work}/build")
run("${CMAKE_COMMAND}" -G Ninja -S "${client}" -B "${dir}" ${flags}
  -DCMAKE_BUILD_TYPE=Release "-DBUILD_SHARED_LIBS=${shared}" "-DGPU_TEST_LIVE=${live}"
  -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF
  "-DGPU_TEST_SDK_ROOT=${work}/B"
  "-DGranit_DIR=${work}/B/granit/lib/cmake/Granit"
  "-Dcaors_DIR=${work}/B/caors/lib/cmake/caors")
run("${CMAKE_COMMAND}" --build "${dir}" --parallel 3)
run("${CMAKE_CTEST_COMMAND}" --test-dir "${dir}" --no-tests=error --output-on-failure)
run("${CMAKE_COMMAND}" --install "${dir}" --prefix "${work}/deploy")
foreach(tree IN ITEMS B fixture build)
  file(RENAME "${work}/${tree}" "${work}/hidden-${tree}")
endforeach()
run_deployment("${work}/deploy")
