// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "granit/standard/slang/effects.slangh"

[[vk::binding(0,0)]] Texture2D<float4> source_image;
[[vk::binding(1,0)]] cbuffer Settings { float4 settings[1]; };

[SpecializationConstant] const int granit_surface_scale = 1;

float4 fetch_pixel(int2 p) {
  return source_image.Load(int3(clamp(p, int2(0,0), int2(settings[0].xy)-1),0));
}

float4 main(float4 position : SV_Position) : SV_Target0 {
  float2 pixel = position.xy;
  if (granit_surface_scale != 0 && settings[0].z > 0)
    pixel *= settings[0].zw;
  float4 c = fetch_pixel(int2(pixel));
  return granit_encode_srgb(c);
}
