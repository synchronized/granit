# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Granit contributors

target_sources(granit_gpu_contract PRIVATE
  core/drive_test.cpp
  core/resource_test.cpp
  core/shader_codec_test.cpp
  core/submission_test.cpp
  mock/diagnostics_test.cpp
  mock/fault_test.cpp
  mock/lifecycle_test.cpp
  mock/mock_backend_test.cpp
)
if(GRANIT_BUILD_SHADER_TOOLS)
  granit_embed_shader_library(TARGET granit_gpu_contract
    INPUT "${GRANIT_TEST_SHADER_DIR}/standard.grshlib" OUTPUT generated/embedded_standard.h)
  granit_embed_shader_library(TARGET granit_gpu_contract
    INPUT "${GRANIT_TEST_SHADER_DIR}/test.grshlib" OUTPUT generated/embedded_test.h
    NAMESPACE app::shaders::test)
  target_sources(granit_gpu_contract PRIVATE core/embedded_test.cpp)
endif()
foreach(tag IN ITEMS submission mock fault resource lifecycle pipeline transfer presentation readback)
  granit_contract(gpu.${tag} "[${tag}]" gpu ${tag})
endforeach()
# 同时命中 fault 的诊断场景由故障组执行一次。
granit_contract(gpu.diagnostics "[diagnostics]~[fault]" gpu diagnostics)
