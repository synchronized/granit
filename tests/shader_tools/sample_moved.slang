// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 验证模板换槽后同一逻辑纹理供给两个采样位置。
struct Uniforms {
  float4 tint[1];
};
[[vk::binding(0, 0)]] ConstantBuffer<Uniforms> colors;
[[vk::binding(3, 0)]] Texture2D<float4> first;
[[vk::binding(4, 0)]] Texture2D<float4> second;
[[vk::binding(5, 0)]] SamplerState filtering;

float4 main() : SV_Target0 {
  float a = first.Sample(filtering, float2(0.25, 0.75)).r;
  float b = second.Sample(filtering, float2(0.75, 0.25)).r;
  return lerp(colors.tint[0], float4(0, 1, 0, 1), (a + b) * 0.5);
}
