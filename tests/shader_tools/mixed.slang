// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Material {
  float4 tint;
  float roughness;
  int mode;
  uint2 flags;
  float4 layers[2];
  float metallic;
};
[[vk::binding(3, 2)]] ConstantBuffer<Material> surface;
[[vk::binding(3, 1)]] Texture2D<float4> image;
[[vk::binding(4, 1)]] SamplerState filtering;

float4 main() : SV_Target0 {
  float2 uv = float2(surface.flags);
  return surface.tint * image.Sample(filtering, uv) +
         surface.layers[surface.mode & 1] * (surface.roughness + surface.metallic);
}
