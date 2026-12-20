// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "granit/standard/slang/surface.slangh"

float4 main() : SV_Target0 {
  return float4(granit_surface.base_color.rgb + granit_surface.emission_metallic.rgb, granit_surface.base_color.a);
}
