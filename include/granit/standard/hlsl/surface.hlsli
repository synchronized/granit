// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#ifndef GRANIT_RENDERING_SURFACE_HLSLI
#define GRANIT_RENDERING_SURFACE_HLSLI

// 第零组只读材质常量，三个向量的含义见 standard_surface。
struct GranitSurface {
  float4 base_color;
  float4 emission_metallic;
  float4 surface_factors;
};
[[vk::binding(0, 0)]] ConstantBuffer<GranitSurface> granit_surface;

#endif
