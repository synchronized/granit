// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Surface {
  float4 opacity;
  float4 cutoff;
};
[[vk::binding(0, 0)]] ConstantBuffer<Surface> surface;
[[vk::binding(1, 0)]] Texture2D<float4> coverage;

void apply_mask(float4 pos) {
  float alpha = coverage.Load(int3(int2(pos.xy), 0)).a * surface.opacity.a;
  clip(alpha - surface.cutoff.a);
}
