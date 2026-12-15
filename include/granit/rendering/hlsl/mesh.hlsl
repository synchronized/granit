// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 位置和法线由几何提供。实例流以列主序保存世界矩阵与裁剪矩阵。
struct Vertex {
  [[vk::location(0)]] float3 position : POSITION;
  [[vk::location(1)]] float3 normal : NORMAL;
  [[vk::location(8)]] float4 w0 : TEXCOORD0;
  [[vk::location(9)]] float4 w1 : TEXCOORD1;
  [[vk::location(10)]] float4 w2 : TEXCOORD2;
  [[vk::location(11)]] float4 w3 : TEXCOORD3;
  [[vk::location(12)]] float4 c0 : TEXCOORD4;
  [[vk::location(13)]] float4 c1 : TEXCOORD5;
  [[vk::location(14)]] float4 c2 : TEXCOORD6;
  [[vk::location(15)]] float4 c3 : TEXCOORD7;
};
struct Output {
  float4 clip : SV_Position;
  [[vk::location(0)]] float3 world : TEXCOORD0;
  [[vk::location(1)]] float3 normal : TEXCOORD1;
};
Output main(Vertex v) {
  Output o;
  float3 p = v.position;
  o.clip = v.c0*p.x + v.c1*p.y + v.c2*p.z + v.c3;
  o.world = v.w0.xyz*p.x + v.w1.xyz*p.y + v.w2.xyz*p.z + v.w3.xyz;
  // 余子式变换后保留行列式符号，支持非均匀缩放和镜像。
  float3 a = cross(v.w1.xyz, v.w2.xyz);
  float3 b = cross(v.w2.xyz, v.w0.xyz);
  float3 c = cross(v.w0.xyz, v.w1.xyz);
  o.normal = (a*v.normal.x + b*v.normal.y + c*v.normal.z) * sign(dot(v.w0.xyz,a));
  return o;
}
