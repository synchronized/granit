// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "mask.slangh"

float4 main(float4 pos : SV_Position) : SV_Target0 {
  apply_mask(pos);
  return surface.opacity;
}
