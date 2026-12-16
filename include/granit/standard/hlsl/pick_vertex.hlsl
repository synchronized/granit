// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Input {
  [[vk::location(0)]] float3 position : POSITION;
  [[vk::location(1)]] float4 c0 : TEXCOORD0;
  [[vk::location(2)]] float4 c1 : TEXCOORD1;
  [[vk::location(3)]] float4 c2 : TEXCOORD2;
  [[vk::location(4)]] float4 c3 : TEXCOORD3;
  [[vk::location(5)]] float4 id : COLOR0;
  [[vk::location(6)]] float4 pixel : TEXCOORD4;
};
struct Output {
  float4 position : SV_Position;
  [[vk::location(0)]] float4 id : COLOR0;
};
Output main(Input v) {
  float3 p = v.position;
  float4 clip = v.c0*p.x + v.c1*p.y + v.c2*p.z + v.c3;
  Output o;
  // 在齐次空间平移并缩放选中像素，保留主视图的深度和透视裁剪。
  o.position = float4(clip.xy * v.pixel.xy + clip.w * v.pixel.zw, clip.zw);
  o.id = v.id;
  return o;
}
