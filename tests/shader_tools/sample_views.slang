// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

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
  return float4(layers.SampleLevel(filtering, float3(0.5, 0.5, 5 - face), 0).r,
                sky.SampleLevel(filtering, direction, 0).r,
                shadow.SampleCmpLevelZero(comparison, float2(0.5, 0.5), p.y < 1 ? 0.25 : 0.75), 1);
}
