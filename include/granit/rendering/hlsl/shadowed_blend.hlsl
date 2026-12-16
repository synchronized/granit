// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#define GRANIT_BLEND
#include "granit/rendering/hlsl/shadow_filter.hlsli"
#include "granit/rendering/hlsl/pbr.hlsli"
float4 main([[vk::location(0)]] float3 world : TEXCOORD0,
            [[vk::location(1)]] float3 normal : TEXCOORD1) : SV_Target0 {
  return granit_output(granit_direct_pbr(world, normal));
}
