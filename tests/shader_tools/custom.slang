// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 使用标准材质输入，自定义通道重排和亮度。
#include "granit/standard/slang/surface.slangh"

float4 main() : SV_Target0 {
  float3 color = granit_surface.base_color.brg * granit_surface.surface_factors.y;
  return float4(color + granit_surface.emission_metallic.rgb, granit_surface.base_color.a);
}
