// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct GranitShadow {
  float4 rows[20];
};
[[vk::binding(2, 0)]] ConstantBuffer<GranitShadow> granit_shadow;
[[vk::binding(3, 0)]] Texture2D<float4> granit_map0;
[[vk::binding(4, 0)]] Texture2D<float4> granit_map1;
[[vk::binding(5, 0)]] Texture2D<float4> granit_map2;
[[vk::binding(6, 0)]] Texture2D<float4> granit_map3;

float4 granit_fetch(uint layer, int2 p) {
  if (layer == 0) return granit_map0.Load(int3(p, 0));
  if (layer == 1) return granit_map1.Load(int3(p, 0));
  if (layer == 2) return granit_map2.Load(int3(p, 0));
  return granit_map3.Load(int3(p, 0));
}
float granit_shadow_factor(uint light, float3 world) {
  float4 settings = granit_shadow.rows[19];
  if (light != (uint)settings.x) return 1.0;
  float z = dot(float4(world, 1.0), granit_shadow.rows[16]);
  if (z < settings.z) return 1.0;
  uint layer = 0;
  while (layer < (uint)settings.y && z > granit_shadow.rows[17][layer]) ++layer;
  if (layer >= (uint)settings.y) return 1.0;
  uint c = layer * 4;
  float4 clip = granit_shadow.rows[c] * world.x + granit_shadow.rows[c+1] * world.y
                + granit_shadow.rows[c+2] * world.z + granit_shadow.rows[c+3];
  if (clip.w <= 0.0) return 1.0;
  float3 p = clip.xyz / clip.w;
  if (any(abs(p.xy) > 1.0) || p.z < 0.0 || p.z > 1.0) return 1.0;
  int size = (int)settings.w;
  int2 center = int2((p.xy * float2(0.5, -0.5) + 0.5) * settings.w);
  float visibility = 0;
  for (int y = -1; y <= 1; ++y) {
    for (int x = -1; x <= 1; ++x) {
      int2 tap = center + int2(x,y);
      if (any(tap < 0) || any(tap >= size)) { visibility += 1; continue; }
      float4 sample_depth = granit_fetch(layer, tap);
      float depth = dot(sample_depth.rgb, float3(65536,256,1)) * (255.0 / 16777215.0);
      visibility += (sample_depth.a == 0 || p.z <= depth + granit_shadow.rows[18][layer]) ? 1 : 0;
    }
  }
  return visibility / 9.0;
}
#define GRANIT_SHADOWS
#include "granit/rendering/hlsl/pbr.hlsli"
float4 main([[vk::location(0)]] float3 world : TEXCOORD0,
            [[vk::location(1)]] float3 normal : TEXCOORD1) : SV_Target0 {
  return float4(granit_direct_pbr(world, normal), 1.0);
}
