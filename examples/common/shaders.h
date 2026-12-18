// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#ifdef GRANIT_TEST_PORTABLE_HEADER
#include GRANIT_TEST_PORTABLE_HEADER
#else
#include "portable.h"
#endif
#include <granit/gpu/shader_library.h>

namespace granit_examples {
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
  return gpu::shader_library::load(artifacts).value();
}
} // namespace granit_examples
