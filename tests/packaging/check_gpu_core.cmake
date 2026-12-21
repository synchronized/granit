# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

cmake_minimum_required(VERSION 3.23)

# 由根工程的 CTest 调用。使用相同的目标工具链，禁止自动拉取源码。
set(args "-DCAORS_BUILD_CACHE_DIR=${cache_root}"
  "-DGPU_TEST_LIVE=${live}" "-DCAORS_BUILD_OFFLINE=ON" "-DEXPECTED_CAORS=${expected_version}"
  -G "${generator}" "-DCMAKE_BUILD_TYPE=${config}" "-DBUILD_SHARED_LIBS=${shared}")
if(toolchain)
  list(APPEND args "-DCMAKE_TOOLCHAIN_FILE=${toolchain}")
else()
  list(APPEND args "-DCMAKE_CXX_COMPILER=${compiler}")
endif()
if(platform)
  list(APPEND args -A "${platform}")
endif()
if(toolset)
  list(APPEND args -T "${toolset}")
endif()
set(dependency "-DCMAKE_PROJECT_INCLUDE=${modules}/CaorsBuild.cmake")

function(run)
  execute_process(COMMAND ${ARGV} COMMAND_ERROR_IS_FATAL ANY)
endfunction()

set(parent_source "${source}")
set(fixture "${CMAKE_CURRENT_LIST_DIR}/gpu")
set(work "${binary}/consumer-check")
set(configuration)
set(ctest_config)
if(config)
  set(ctest_config -C "${config}")
  set(configuration --config "${config}")
endif()

# 先安装再迁移。使用唯一前缀，避免旧文件掩盖安装清单缺失。
string(RANDOM LENGTH 10 token)
set(stage "${work}/stage-${token}")
set(prefix "${work}/relocated-${token}")
run("${CMAKE_COMMAND}" --install "${binary}" ${configuration} --prefix "${stage}")
file(RENAME "${stage}" "${prefix}")
if(sdk_binary)
  set(sdk "${work}/sdk-${token}")
  run("${CMAKE_COMMAND}" --install "${sdk_binary}" ${configuration} --prefix "${stage}")
  file(RENAME "${stage}" "${sdk}")
  set(runtime_dir "${sdk}/${libdir}/cmake/caors")
endif()
if("$ENV{GRANIT_CANDIDATE}" STREQUAL "ON")
  # 保留两个独立前缀，先生成最终归档，再从解包后的树执行所有消费验证。
  if(NOT sdk_binary)
    message(FATAL_ERROR "候选 SDK 需要配套 Caors 安装树")
  endif()
  get_filename_component(preset "${binary}" NAME)
  set(bundle "${work}/bundle-${token}")
  file(MAKE_DIRECTORY "${bundle}")
  file(RENAME "${prefix}" "${bundle}/granit")
  file(RENAME "${sdk}" "${bundle}/caors")
  # 候选父工程只编译已核对的源码归档，安装消费者仍独立验证平台 SDK。
  set(source_sha "$ENV{GRANIT_SOURCE_SHA256}")
  if(source_sha OR DEFINED ENV{GITHUB_ACTIONS})
    set(source_archive "${source}/build/candidate/granit-source.tar.gz")
    file(SHA256 "${source_archive}" actual)
    if(NOT actual STREQUAL source_sha)
      message(FATAL_ERROR "候选源码包与冻结摘要不符")
    endif()
    set(parent_source "${work}/src-${token}/granit")
    file(ARCHIVE_EXTRACT INPUT "${source_archive}" DESTINATION "${work}/src-${token}")
    if(NOT EXISTS "${parent_source}/CMakeLists.txt")
      message(FATAL_ERROR "候选源码包缺少工程入口")
    endif()
  endif()
  include("${CMAKE_CURRENT_LIST_DIR}/sdk_inventory.cmake")
  record_sdk()
  set(archive "${binary}/granit-${preset}.tar.gz")
  run("${CMAKE_COMMAND}" -E chdir "${bundle}" "${CMAKE_COMMAND}" -E tar czf
    "${archive}" --format=gnutar granit caors sdk.json)
  file(SHA256 "${archive}" accepted_digest)
  set(extracted "${work}/unpacked-${token}")
  file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${extracted}")
  verify_sdk_tree("${extracted}")
  set(prefix "${extracted}/granit")
  set(runtime_dir "${extracted}/caors/${libdir}/cmake/caors")
  set(sdk "${extracted}/caors")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/deployment.cmake")
check_sdk()
if(sdk_binary AND EXISTS "${sdk}/${libdir}/cmake/Tracy/TracyConfig.cmake")
  # 每次迁移到新前缀后都使用本次安装的 Tracy，避免消费工程沿用缓存中的旧路径。
  list(APPEND args "-DTracy_DIR=${sdk}/${libdir}/cmake/Tracy")
endif()
list(APPEND args "-Dcaors_DIR=${runtime_dir}")
foreach(mode IN ITEMS installed parent)
  set(dir "${work}/${mode}")
  set(client "${fixture}")
  if(mode STREQUAL "installed")
    # 独立复制调用方与测试输入，不向消费者开放源码目录、构建缓存或宿主工具。
    set(client "${work}/fixture/tests/packaging/gpu")
    set(dir "${work}/isolated")
    # 复用构建目录时也不能让旧测试头掩盖对私有实现的依赖。
    file(REMOVE "${work}/fixture/tests/support/shaders/native.h"
      "${work}/fixture/tests/backends/common/progress.cpp")
    file(COPY "${fixture}/" DESTINATION "${client}")
    foreach(group IN ITEMS backends/common regression/rendering stress assets/shaders)
      file(COPY "${fixture}/../../${group}/" DESTINATION "${work}/fixture/tests/${group}"
        PATTERN "progress.cpp" EXCLUDE)
    endforeach()
    file(COPY "${fixture}/../../support/drive.h" DESTINATION "${work}/fixture/tests/support")
    file(COPY "${fixture}/../../support/shaders/shaders.h"
      "${fixture}/../../support/shaders/library.h"
      "${fixture}/../../support/shaders/assets.cmake" DESTINATION "${work}/fixture/tests/support/shaders")
    set(inputs "-DGranit_DIR=${prefix}/${libdir}/cmake/Granit"
      -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF)
  else()
    set(inputs -DHOST_RUNTIME=ON -DHOST_TOOLS=OFF "-DCHECK_MATH=ON" "-DGPU_SOURCE=${parent_source}" "-DMODULES=${modules}")
  endif()
  run("${CMAKE_COMMAND}" -S "${client}" -B "${dir}" ${args} ${inputs})
  run("${CMAKE_COMMAND}" --build "${dir}" ${configuration})
  run("${CMAKE_CTEST_COMMAND}" --test-dir "${dir}" ${ctest_config}
    -LE "^stress$" --no-tests=error --output-on-failure)
  if(mode STREQUAL "installed")
    check_deployment("${dir}")
  endif()
  if(sdl3)
    # 隔离可选宿主，保留无 SDL3 的父工程及安装消费检查。
    set(dir "${work}/sdl-${mode}")
    run("${CMAKE_COMMAND}" -S "${fixture}" -B "${dir}" ${args} ${inputs}
      -DGPU_TEST_SDL3=ON "-DSDL3_DIR=${sdl3}")
    run("${CMAKE_COMMAND}" --build "${dir}" ${configuration} --target lifecycle)
    run("${CMAKE_CTEST_COMMAND}" --test-dir "${dir}" ${ctest_config}
      -R "^gpu[.]lifecycle[.]surfaces$" --no-tests=error --output-on-failure)
  endif()
endforeach()

# 仅宿主工具已启用的原生配置需要 Slang，运行库与交叉编译验收保持离线独立。
if(host_tools)
  foreach(runtime IN ITEMS OFF ON)
    set(dir "${work}/parent-tools-${runtime}")
    run("${CMAKE_COMMAND}" -S "${fixture}" -B "${dir}" ${args}
      "-DGPU_SOURCE=${parent_source}" "-DMODULES=${modules}" "-DGRANIT_SLANG_ROOT=${slang_root}"
      "-DHOST_RUNTIME=${runtime}" -DHOST_TOOLS=ON)
    run("${CMAKE_COMMAND}" --build "${dir}" ${configuration} --target granit_shader_compiler)
  endforeach()
endif()

function(expect_failure name expected)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -S "${source}" -B "${work}/reject-${name}" ${args} ${ARGN}
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error ENCODING UTF-8
  )
  if(result EQUAL 0 OR NOT error MATCHES "${expected}")
    message(FATAL_ERROR "${name} 未得到预期错误 ${expected}：${output}${error}")
  endif()
endfunction()

if(backend STREQUAL "WEBGPU")
  set(wrong VULKAN)
  expect_failure(host_tools "GRANIT_BUILD_SHADER_TOOLS"
    -DGRANIT_BUILD_RUNTIME=OFF -DGRANIT_BUILD_SHADER_TOOLS=ON)
else()
  set(wrong WEBGPU)
endif()
if(backend STREQUAL "VULKAN")
  expect_failure(no_targets "GRANIT_BUILD_SHADER_TOOLS"
    -DGRANIT_BUILD_RUNTIME=OFF -DGRANIT_BUILD_SHADER_TOOLS=OFF)
  expect_failure(examples_without_runtime "GRANIT_BUILD_RUNTIME=ON"
    -DGRANIT_BUILD_RUNTIME=OFF -DGRANIT_BUILD_SHADER_TOOLS=ON -DGRANIT_BUILD_EXAMPLES=ON)
endif()
# 源码模块只有版本吻合后才允许加载。
file(MAKE_DIRECTORY "${work}/wrong-version/cmake")
file(WRITE "${work}/wrong-version/cmake/caors_version.cmake" "set(CAORS_PROJECT_VERSION 0.0.0)")
file(WRITE "${work}/wrong-version/cmake/CaorsBuild.cmake" "message(FATAL_ERROR bad-module)")
include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/dependencies/caors_pin.cmake")
expect_failure(version "Caors ${granit_caors_version}" "${dependency}"
  "-DGRANIT_CAORS_SOURCE_DIR=${work}/wrong-version")
expect_failure(runtime_missing "caors" "${dependency}" "-DCMAKE_DISABLE_FIND_PACKAGE_caors=ON")
expect_failure(missing "GRANIT_CAORS_SOURCE_DIR" "${dependency}"
  "-DGRANIT_CAORS_SOURCE_DIR=${work}/absent")
expect_failure(wrong "GRANIT_GPU_BACKEND" "${dependency}" "-DGRANIT_GPU_BACKEND=${wrong}")
expect_failure(disabled "GRANIT_GPU_BACKEND" "${dependency}" "-DGRANIT_GPU_BACKEND=OFF")
if(backend STREQUAL "WEBGPU")
  expect_failure(shared "Emscripten" "${dependency}" "-DBUILD_SHARED_LIBS=ON")
endif()
if(DEFINED accepted_digest)
  file(SHA256 "${archive}" current_digest)
  if(NOT current_digest STREQUAL accepted_digest)
    message(FATAL_ERROR "验收期间 SDK 归档已变化")
  endif()
  file(WRITE "${archive}.sha256" "${accepted_digest}\n")
endif()
