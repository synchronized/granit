// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "library.h"
#ifdef GRANIT_TEST_ENCODED_HEADER
#include GRANIT_TEST_ENCODED_HEADER
#ifndef GRANIT_TEST_RELOAD_STAGES
#error "独立验收需要包含重载制品的 standard.h，请运行 granit_test_assets"
#endif
#include <cstdlib>
#include <cstring>
#endif

namespace granit_tests {
namespace gpu = granit::gpu;
// 自定义前向用例混用标准片元与测试顶点，显式构建独立阶段库。
inline gpu::shader_library library() {
  gpu::shader_artifact artifacts[] = {portable::artifact("pick_vertex"),
                                      portable::artifact("canvas_world"),
                                      portable::artifact("canvas_vertex"),
                                      portable::artifact("canvas_image"),
                                      portable::artifact("canvas_solid"),
                                      portable::artifact("fullscreen"),
                                      portable::artifact("filmic"),
                                      portable::artifact("fxaa"),
                                      portable::artifact("encode_srgb"),
                                      portable::artifact("triangle"),
                                      portable::artifact("distant"),
                                      portable::artifact("mesh"),
                                      portable::artifact("sky_vertex"),
                                      portable::artifact("sky"),
                                      portable::artifact("ibl"),
                                      portable::artifact("shadow_ibl"),
                                      portable::artifact("forward"),
                                      portable::artifact("forward_blend"),
                                      portable::artifact("shadowed_blend"),
                                      portable::artifact("ibl_blend"),
                                      portable::artifact("shadow_ibl_blend"),
                                      portable::artifact("cast"),
                                      portable::artifact("shadowed"),
                                      portable::artifact("lit"),
                                      portable::artifact("unlit"),
                                      portable::artifact("custom")};
#ifdef GRANIT_TEST_ENCODED_HEADER
  // 整批校验双目标制品。当前平台的代码必须与独立验证过的基准逐字节相同。
  static const auto decoded =
      gpu::shader_library::load_archive(standard_shaders::archive()).value();
  const auto format = gpu::target_shader_format();
  const auto program = decoded.find_program({"standard", "mesh_forward", format});
  if (!program || !program->vertex || !program->fragment ||
      program->vertex != decoded.find("mesh", format) ||
      program->fragment != decoded.find("forward", format))
    std::abort();
  for (auto& reference : artifacts) {
    if (reference.name == "triangle" || reference.name == "distant" || reference.name == "lit" ||
        reference.name == "custom")
      continue;
    auto* item = decoded.find(reference.name, gpu::target_shader_format());
    const auto unit = reference.code.format() == gpu::shader_format::spirv ? 4u : 1u;
    if (!item || item->code.count() != reference.code.count() ||
        std::memcmp(item->code.data(), reference.code.data(),
                    static_cast<std::size_t>(reference.code.count()) * unit) != 0)
      std::abort();
    reference = *item;
  }
#endif
  return gpu::shader_library::load(artifacts).value();
}
} // namespace granit_tests
