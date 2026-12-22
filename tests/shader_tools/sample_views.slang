// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "granit/standard/slang/effects.slangh"

[[vk::binding(0, 0)]] Texture2DArray<float4> layers;
[[vk::binding(1, 0)]] TextureCube<float4> sky;
[[vk::binding(2, 0)]] DepthTexture2D shadow;
[[vk::binding(3, 0)]] SamplerState filtering;
[[vk::binding(4, 0)]] SamplerComparisonState comparison;

float4 main(float4 p : SV_Position) : SV_Target0 {
  uint face = uint(p.x) % 6;
  float sign = (face & 1) == 0 ? 1.0 : -1.0;
  float3 direction = face < 2 ? float3(sign, 0, 0) :
                     face < 4 ? float3(0, sign, 0) : float3(0, 0, sign);
  if (p.y > 1)
    direction += float3(0.2, 0.25, 0.3);
  float red = sky.SampleLevel(filtering, direction, 0).r;
  GranitBrdf b = granit_brdf(float3(red, red, red), 1, 1);
  // 按面翻转法线、光向与视向，保持正入射，并让光照分支在设备上求值。
  float3 n = float3(0, 0, sign);
  float3 direct = granit_direct_light(b, n, n, n, float3(1,1,1));
  float3 indirect = granit_indirect_light(b, 0, 1, float2(1,0), 1);
  float alpha = granit_encode_srgb(granit_filmic(float4(direct + indirect, 1), 1)).r;
  alpha *= granit_shadow_visibility(float4(0.5, 0, 0, 1), 0.25 * red, 0);
  return float4(layers.SampleLevel(filtering, float3(0.5, 0.5, 5 - face), 0).r,
                red,
                shadow.SampleCmpLevelZero(comparison, float2(0.5, 0.5), p.y < 1 ? 0.25 : 0.75), alpha);
}
