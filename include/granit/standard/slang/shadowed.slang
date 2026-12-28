// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "granit/standard/slang/shadow_filter.slangh"
#include "granit/standard/slang/pbr.slangh"
float4 main(bool front : SV_IsFrontFace,
            [[vk::location(0)]] float3 world,
            [[vk::location(1)]] float3 normal) : SV_Target0 {
  normal = granit_face_normal(normal, front);
  return granit_output(granit_direct_pbr(world, normal));
}
