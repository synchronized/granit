// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "granit/standard/slang/environment.slangh"
float4 main([[vk::location(0)]] float2 ndc:TEXCOORD0):SV_Target0 {
  if (granit_uniform_environment()) return granit_finish_environment(float4(granit_uniform_radiance(),1));
  float4 p=granit_env.rows[2]*ndc.x+granit_env.rows[3]*ndc.y+granit_env.rows[5];
  float4 q=p+granit_env.rows[4]*0.5;
  float3 d=q.xyz*p.w-p.xyz*q.w;
  return granit_finish_environment(float4(granit_environment(d,0,false),1));
}
