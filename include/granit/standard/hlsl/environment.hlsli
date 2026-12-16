// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#ifndef GRANIT_ENVIRONMENT_HLSLI
#define GRANIT_ENVIRONMENT_HLSLI
struct GranitEnvironment { float4 rows[6]; };
[[vk::binding(7,0)]] ConstantBuffer<GranitEnvironment> granit_env;
[[vk::binding(8,0)]] Texture2D<float4> granit_atlas;

float3 granit_texel(int2 p) {
  float4 t = granit_atlas.Load(int3(p,0));
  return t.rgb * exp2(round(t.a*255.0)-128.0);
}
float3 granit_environment(float3 d, int level, bool diffuse) {
  float4 e = granit_env.rows[0];
  d.xz = float2(d.x*e.z-d.z*e.w, d.x*e.w+d.z*e.z);
  float3 a=abs(d);
  int face;
  float2 uv;
  if (a.x>=a.y && a.x>=a.z) {
    face=d.x>0?0:1;
    uv=float2(d.x>0?-d.z:d.z,-d.y)/a.x;
  } else if (a.y>=a.z) {
    face=d.y>0?2:3;
    uv=float2(d.x,d.y>0?d.z:-d.z)/a.y;
  } else {
    face=d.z>0?4:5;
    uv=float2(d.z>0?d.x:-d.x,-d.y)/a.z;
  }
  int n=(int)e.x;
  int edge=diffuse?min(n,16):n>>level;
  int2 origin=int2(face*edge,diffuse?2*n:2*(n-edge));
  float2 xy=clamp((uv*0.5+0.5)*edge-0.5,0.0,(float)(edge-1));
  int2 p=int2(xy);
  int2 q=min(p+1,edge-1);
  float2 t=frac(xy);
  // RGBE 解码后在线性空间插值，采样范围限制在当前面内。
  float3 x=lerp(granit_texel(origin+p),granit_texel(origin+int2(q.x,p.y)),t.x);
  float3 y=lerp(granit_texel(origin+int2(p.x,q.y)),granit_texel(origin+q),t.x);
  return lerp(x,y,t.y)*e.y;
}
#endif
