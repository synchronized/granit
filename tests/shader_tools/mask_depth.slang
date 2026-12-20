// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#define DEPTH_LAYOUT 1
#include "mask.slangh"

void main(float4 pos : SV_Position) {
  apply_mask(pos);
}
