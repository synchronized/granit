// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "color.hlsli"
#include "color.hlsli"
#if 0
#include "unused.hlsli"
#endif
float4 main(uint i : SV_VertexID) : SV_Position {
  float2 p = float2((i << 1) & 2, i & 2);
  return float4(p * scale - scale, 0, 1);
}
