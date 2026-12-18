// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Uniforms {
  float4 tint[1];
};
[[vk::binding(0, 0)]] ConstantBuffer<Uniforms> colors;
[[vk::binding(1, 0)]] Texture2D<float4> image;
[[vk::binding(2, 0)]] SamplerState filtering;

float4 main() : SV_Target0 {
  float red = image.Sample(filtering, float2(0.25, 0.75)).r;
  return lerp(colors.tint[0], float4(0, 1, 0, 1), red);
}
