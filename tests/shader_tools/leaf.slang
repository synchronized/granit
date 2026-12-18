// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#if !defined(LEAF_ALPHA) || (LEAF_ALPHA != 0 && LEAF_ALPHA != 7)
#error Missing or invalid AlphaTest
#endif
#if LEAF_ALPHA == 7
#include "mask.slangh"
#else
void apply_mask(float4 pos) {}
#endif

// 与入口配对的宏由投影结果提供。多传 Detail 会使深度和阴影入口不可见。
#ifdef LEAF_DETAIL
float4 color(float4 pos : SV_Position) : SV_Target0 {
  apply_mask(pos);
  return float4(LEAF_DETAIL, 0, 0, 1);
}
#else
void depth(float4 pos : SV_Position) {
  apply_mask(pos);
}
float4 shadow(float4 pos : SV_Position) : SV_Target0 {
  apply_mask(pos);
  return float4(pos.zzz, 1);
}
#endif
