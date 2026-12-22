// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/rendering/material_layout.h>

int main() {
  namespace rd = granit::rendering;
  namespace gpu = granit::gpu;
  const gpu::shader_binding block{0, 0, gpu::binding_kind::uniform_buffer,
                                  gpu::shader_stage::fragment, 16};
  const gpu::shader_member field{"gain", 0, 0, 0, 4, 4, 0, 1, {}, gpu::scalar_kind::float32, 1};
  const rd::parameter_desc gain{caors::guid::from_bytes({1}), "gain", "gain", 0.5f};
  auto result = rd::material_layout::resolve(
      gpu::shader_format::spirv, {"main", gpu::shader_stage::fragment, {&block, 1}, {&field, 1}},
      {"surface", {&gain, 1}});
  return result.ok() && result.value().pack().value().size() == 16 ? 0 : 1;
}
