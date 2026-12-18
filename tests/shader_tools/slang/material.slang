// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct ColorBlock { float4 color; };
[vk::binding(0, 1)] ConstantBuffer<ColorBlock> light;
[vk::binding(0, 2)] ConstantBuffer<ColorBlock> surface;

[shader("fragment")]
float4 shadeFS(float2 uv : TEXCOORD0) : SV_Target
{
    return light.color * surface.color * uv.x;
}
