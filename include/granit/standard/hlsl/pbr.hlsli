// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#ifndef GRANIT_RENDERING_PBR_HLSLI
#define GRANIT_RENDERING_PBR_HLSLI
#include "surface.hlsli"
#include "lighting.hlsli"

// 线性空间直接光照。相机、光源和表面位置均以米为单位。
float4 granit_output(float3 radiance) {
#ifdef GRANIT_BLEND
  return float4(radiance, saturate(granit_surface.base_color.a));
#else
  return float4(radiance, 1.0);
#endif
}

float3 granit_direct_pbr(float3 position, float3 normal) {
  float3 sum = granit_surface.emission_metallic.rgb;
  float3 view = granit_lights.rows[0].xyz - position;
  if (dot(view, view) == 0 || dot(normal, normal) == 0) return sum;
  float3 n = normalize(normal);
  float3 v = normalize(view);
  float nv = saturate(dot(n, v));
  if (nv <= 0.0) return sum;
  float metallic = saturate(granit_surface.emission_metallic.w);
  float3 base = saturate(granit_surface.base_color.rgb);
  float3 f0 = lerp(0.04, base, metallic);
  float rough = clamp(granit_surface.surface_factors.x, 0.045, 1.0);
  float a2 = rough * rough * rough * rough;
  const float inv_pi = 0.31830988618;
  uint count = min((uint)granit_lights.rows[0].w, 16u);
  for (uint i = 0; i < count; ++i) {
    float3 l;
    float3 incident = granit_incident(i, position, l);
#ifdef GRANIT_SHADOWS
    incident *= granit_shadow_factor(i, position);
#endif
    float nl = saturate(dot(n, l));
    if (nl <= 0.0) continue;
    float3 h = normalize(v + l);
    float nh = saturate(dot(n, h));
    float t = 1.0 - saturate(dot(v, h));
    float3 f = f0 + (1.0 - f0) * (t*t*t*t*t);
    float denom = (1.0 - nh*nh) + a2 * nh*nh;
    float distribution = inv_pi * a2 / (denom * denom);
    float gv = nl * sqrt(nv*nv*(1.0-a2) + a2);
    float gl = nv * sqrt(nl*nl*(1.0-a2) + a2);
    float visibility = 0.5 / max(gv + gl, 1e-7);
    float3 diffuse = (1.0 - metallic) * base * (1.0 - f) * inv_pi;
    sum += incident * nl * (diffuse + distribution * visibility * f);
  }
  return sum;
}
#endif
