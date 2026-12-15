// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Surface {
  float4 base_color;
  float4 emission_metallic;
  float4 surface_factors;
};
[[vk::binding(0, 0)]] ConstantBuffer<Surface> surface;

float4 main() : SV_Target0 {
  return float4(surface.base_color.rgb + surface.emission_metallic.rgb, surface.base_color.a);
}
