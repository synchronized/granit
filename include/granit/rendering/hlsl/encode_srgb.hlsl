// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

[[vk::binding(0,0)]] Texture2D<float4> source_image;
[[vk::binding(1,0)]] cbuffer Settings { float4 settings[1]; };

float4 fetch_pixel(int2 p) {
  return source_image.Load(int3(clamp(p, int2(0,0), int2(settings[0].xy)-1),0));
}

float4 main(float4 position : SV_Position) : SV_Target0 {
  float4 c = fetch_pixel(int2(position.xy));
  if (c.a <= 0) return 0;
  float3 x = saturate(c.rgb / c.a);
  float3 high = 1.055 * pow(x, 1.0/2.4) - 0.055;
  float3 y = lerp(12.92*x, high, step(0.0031308, x));
  return float4(y*c.a, c.a);
}
