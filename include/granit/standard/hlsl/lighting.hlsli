// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#ifndef GRANIT_RENDERING_LIGHTING_HLSLI
#define GRANIT_RENDERING_LIGHTING_HLSLI

struct GranitLights {
  float4 rows[65];
};
[[vk::binding(1, 0)]] ConstantBuffer<GranitLights> granit_lights;

// 世界空间入射光。返回垂直于光线的照度，方向从表面指向灯。
float3 granit_incident(uint index, float3 position, out float3 to_light) {
  uint row = 1 + index * 4;
  float4 source = granit_lights.rows[row];
  float4 axis = granit_lights.rows[row + 1];
  float4 power = granit_lights.rows[row + 2];
  to_light = -axis.xyz;
  float attenuation = 1.0;
  if (source.w != 0) {
    float3 delta = source.xyz - position;
    float d2 = dot(delta, delta);
    if (d2 <= 0.0) return 0.0;
    float d = sqrt(d2);
    to_light = delta / d;
    attenuation = 1.0 / max(d2, 0.0001);
    if (axis.w > 0.0) {
      float ratio = saturate(d / axis.w);
      attenuation *= 1.0 - ratio * ratio * ratio * ratio;
    }
    if (source.w == 2) {
      float2 cone = granit_lights.rows[row + 3].xy;
      float t = saturate((dot(-to_light, axis.xyz) - cone.y) / (cone.x - cone.y));
      attenuation *= t * t;
    }
  }
  return power.rgb * (power.w * attenuation);
}
#endif
