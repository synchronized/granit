// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#define GRANIT_BLEND
#include "granit/standard/slang/shadow_filter.slangh"
#include "granit/standard/slang/pbr.slangh"
float4 main([[vk::location(0)]] float3 world,
            [[vk::location(1)]] float3 normal) : SV_Target0 {
  return granit_output(granit_direct_pbr(world, normal));
}
