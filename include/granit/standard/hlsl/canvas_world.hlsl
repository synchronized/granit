// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Output {
  float4 position : SV_Position;
  [[vk::location(0)]] float4 color : COLOR0;
};

Output main([[vk::location(0)]] float4 clip : POSITION,
            [[vk::location(1)]] float4 color : COLOR0) {
  Output o;
  o.position = clip;
  o.color = color;
  return o;
}
