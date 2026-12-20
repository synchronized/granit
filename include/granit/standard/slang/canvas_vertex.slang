// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Input {
  [[vk::location(0)]] float2 position;
  [[vk::location(1)]] float2 uv;
  [[vk::location(2)]] float4 color;
};
struct Output {
  float4 position : SV_Position;
  [[vk::location(0)]] float4 color;
  [[vk::location(1)]] float2 uv;
};
Output main(Input v) {
  Output o;
  o.position = float4(v.position, 0, 1);
  o.uv = v.uv;
  o.color = v.color;
  return o;
}
