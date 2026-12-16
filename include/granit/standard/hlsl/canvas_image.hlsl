// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

[[vk::binding(0,0)]] Texture2D<float4> image;
[[vk::binding(1,0)]] SamplerState sampling;

float4 main([[vk::location(0)]] float4 color : COLOR0,
            [[vk::location(1)]] float2 uv : TEXCOORD0) : SV_Target0 {
  return image.Sample(sampling, uv) * color;
}
