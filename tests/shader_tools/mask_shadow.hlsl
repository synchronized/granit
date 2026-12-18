// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "mask.hlsli"

#define main encode_depth
#include "granit/standard/hlsl/cast.hlsl"
#undef main

float4 main(float4 pos : SV_Position) : SV_Target0 {
  apply_mask(pos);
  return encode_depth(pos);
}
