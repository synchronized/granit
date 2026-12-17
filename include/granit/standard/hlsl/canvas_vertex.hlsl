// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Input {
  [[vk::location(0)]] float2 position : POSITION;
  [[vk::location(1)]] float2 uv : TEXCOORD0;
  [[vk::location(2)]] float4 color : COLOR0;
};
struct Output {
  float4 position : SV_Position;
  [[vk::location(0)]] float4 color : COLOR0;
  [[vk::location(1)]] float2 uv : TEXCOORD0;
};
Output main(Input v) {
  Output o;
  o.position = float4(v.position, 0, 1);
  o.uv = v.uv;
  o.color = v.color;
  return o;
}
