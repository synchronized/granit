// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "granit/standard/slang/pbr.slangh"

// 固定原点和法线，便于分别核对各光源的响应。
float4 main() : SV_Target0 {
  return float4(granit_direct_pbr(float3(0, 0, 0), float3(0, 0, 1)), 1);
}
