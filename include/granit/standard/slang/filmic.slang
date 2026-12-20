// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

[[vk::binding(0,0)]] Texture2D<float4> source_image;
[[vk::binding(1,0)]] cbuffer Settings { float4 settings[1]; };

float4 main(float4 position : SV_Position) : SV_Target0 {
  float4 c = source_image.Load(int3(int2(position.xy),0));
  if (c.a <= 0) return 0;
  // 先还原直通颜色。极亮输入限制到半精度可分辨的白点，避免平方溢出。
  float3 x = clamp((c.rgb / c.a) * settings[0].x, 0.0, 65504.0);
  float3 y = x * (x + 0.1) / (x * (x + 0.6) + 0.15);
  return float4(y * c.a, c.a);
}
