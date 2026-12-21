// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "native.h"
#ifdef GRANIT_TEST_PORTABLE_HEADER
#include GRANIT_TEST_PORTABLE_HEADER
#else
#include "portable.h"
#endif
#include <granit/gpu/shader_library.h>

#ifdef GRANIT_TEST_ENCODED_HEADER
#include GRANIT_TEST_ENCODED_HEADER
#include <cstdlib>
#include <cstring>
#endif

namespace granit_tests {
namespace gpu = granit::gpu;
// 宿主工具已逐项比较两种目标的实际布局。制品携带原始逻辑名称。
inline gpu::shader_library library() {
  gpu::shader_artifact artifacts[] = {portable::pick_vertex_artifact(),
                                      portable::canvas_world_artifact(),
                                      portable::canvas_vertex_artifact(),
                                      portable::canvas_image_artifact(),
                                      portable::canvas_solid_artifact(),
                                      portable::fullscreen_artifact(),
                                      portable::filmic_artifact(),
                                      portable::fxaa_artifact(),
                                      portable::encode_srgb_artifact(),
                                      portable::triangle_artifact(),
                                      portable::distant_artifact(),
                                      portable::mesh_artifact(),
                                      portable::sky_vertex_artifact(),
                                      portable::sky_artifact(),
                                      portable::ibl_artifact(),
                                      portable::shadow_ibl_artifact(),
                                      portable::forward_artifact(),
                                      portable::forward_blend_artifact(),
                                      portable::shadowed_blend_artifact(),
                                      portable::ibl_blend_artifact(),
                                      portable::shadow_ibl_blend_artifact(),
                                      portable::cast_artifact(),
                                      portable::shadowed_artifact(),
                                      portable::lit_artifact(),
                                      portable::unlit_artifact(),
                                      portable::custom_artifact()};
#ifdef GRANIT_TEST_ENCODED_HEADER
  // 整批解码两端制品。当前平台的代码必须与独立验证过的基准逐字节相同。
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
