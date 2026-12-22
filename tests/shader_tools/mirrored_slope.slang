// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "color.slangh"

float4 main(uint i : SV_VertexID) : SV_Position {
  float2 p = float2((i << 1) & 2, i & 2);
  float2 xy = (p * scale - scale) * float2(-1, 1);
  return float4(xy, 0.5 + 0.5 * xy.x, 1);
}
