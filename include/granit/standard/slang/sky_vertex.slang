// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

[SpecializationConstant] const int granit_sky_far = 0;
struct Output {
  float4 position : SV_Position;
  [[vk::location(0)]] float2 ndc;
};
Output main(uint i : SV_VertexID) {
  Output o;
  o.ndc = float2((i<<1)&2,i&2)*2.0-1.0;
  o.position = float4(o.ndc,granit_sky_far != 0 ? 1.0 : 0.0,1);
  return o;
}
