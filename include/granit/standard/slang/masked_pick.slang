// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "granit/standard/slang/mask_pass.slangh"

float4 main([[vk::location(0)]] float4 id, [[vk::location(1)]] float4 uv) : SV_Target0 {
  granit_clip_uv(uv);
  return id;
}
