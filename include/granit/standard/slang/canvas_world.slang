// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Output {
  float4 position : SV_Position;
  [[vk::location(0)]] float4 color;
};

Output main([[vk::location(0)]] float4 clip,
            [[vk::location(1)]] float4 color) {
  Output o;
  o.position = clip;
  o.color = color;
  return o;
}
