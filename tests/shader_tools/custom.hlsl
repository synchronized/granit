// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 使用标准材质输入，自定义通道重排和亮度。
struct Surface {
  float4 base_color;
  float4 emission_metallic;
  float4 surface_factors;
};
[[vk::binding(0, 0)]] ConstantBuffer<Surface> surface;

float4 main() : SV_Target0 {
  float3 color = surface.base_color.brg * surface.surface_factors.y;
  return float4(color + surface.emission_metallic.rgb, surface.base_color.a);
}
