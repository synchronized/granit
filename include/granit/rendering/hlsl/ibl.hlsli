// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "environment.hlsli"
#include "pbr.hlsli"
float4 main([[vk::location(0)]] float3 world : TEXCOORD0,
            [[vk::location(1)]] float3 normal : TEXCOORD1) : SV_Target0 {
  float3 direct=granit_direct_pbr(world,normal);
  float3 eye=granit_lights.rows[0].xyz-world;
  if(dot(eye,normal)<=0) return granit_output(direct);
  float3 n=normalize(normal),v=normalize(eye);
  float nv=saturate(dot(n,v));
  float3 base=saturate(granit_surface.base_color.rgb);
  float metal=saturate(granit_surface.emission_metallic.w);
  float rough=clamp(granit_surface.surface_factors.x,0.045,1.0);
  float3 f0=lerp(0.04,base,metal);
  float3 diffuse=granit_environment(n,0,true)*base*(1-metal)*(1-f0);
  int edge=(int)granit_env.rows[0].x;
  float levels=granit_env.rows[1].x;
  float lod=rough*levels;
  float3 r=reflect(-v,n);
  float3 filtered=lerp(granit_environment(r,(int)lod,false),
      granit_environment(r,min((int)levels,(int)lod+1),false),frac(lod));
  int2 cell=min(int2(float2(nv,rough)*32),31);
  cell.y+=2*edge+min(edge,16);
  float2 ab=granit_atlas.Load(int3(cell,0)).rg;
  float3 indirect=diffuse+filtered*(f0*ab.x+ab.y);
  return granit_output(direct+indirect*saturate(granit_surface.surface_factors.y));
}
