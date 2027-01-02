// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "granit/standard/slang/effects.slangh"

[[vk::binding(0,0)]] Texture2D<float4> source_image;
[[vk::binding(1,0)]] cbuffer Settings { float4 settings[1]; };

[SpecializationConstant] const int granit_surface_scale = 1;
[SpecializationConstant] const int granit_surface_filmic = 1;

float4 fetch_pixel(int2 p) {
  return source_image.Load(int3(clamp(p, int2(0,0), int2(settings[0].xy)-1),0));
}

[SpecializationConstant] const int granit_surface_bilinear = 1;
float4 main(float4 position : SV_Position) : SV_Target0 {
  float2 pixel = position.xy;
  // 负横向比例选择线性预乘颜色的双线性过滤，最后才做 sRGB 编码。
  if (granit_surface_bilinear != 0 && settings[0].z < 0) {
    float2 p = pixel * abs(settings[0].zw) - 0.5;
    int2 i = int2(floor(p));
    float2 t = frac(p);
    float4 a = lerp(fetch_pixel(i), fetch_pixel(i + int2(1,0)), t.x);
    float4 b = lerp(fetch_pixel(i + int2(0,1)), fetch_pixel(i + int2(1,1)), t.x);
    return granit_encode_srgb(lerp(a,b,t.y));
  }
  if (granit_surface_scale != 0 && settings[0].z > 0)
    pixel *= settings[0].zw;
  float4 c = fetch_pixel(int2(pixel));
  // 原尺寸输出时 zw 不参与缩放，w 可携带正曝光。保留中间 RGBA8 的量化。
  if (granit_surface_filmic != 0 && settings[0].z == 0 && settings[0].w > 0) {
    // 完全不透明时预乘与直通颜色相同，保留相同的曝光与量化。
    if (c.a == 1.0) {
      float3 rgb=granit_filmic(float4(c.rgb,1.0),settings[0].w).rgb;
      rgb=round(saturate(rgb)*255.0)*(1.0/255.0);
      return granit_encode_srgb(float4(rgb,1.0));
    }
    c = round(saturate(granit_filmic(c,settings[0].w))*255.0)*(1.0/255.0);
  }
  return granit_encode_srgb(c);
}
