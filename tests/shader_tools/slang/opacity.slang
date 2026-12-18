// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 用常量插值隔离两个布尔特化参数的顺序。
struct Output {
  float4 position : SV_Position;
  float opacity : TEXCOORD0;
};
[shader("vertex")]
Output opacityVS(uint id : SV_VertexID) {
  Output result;
  result.position = float4(id == 1 ? 3.0 : -1.0, id == 2 ? 3.0 : -1.0, 0.5, 1.0);
  result.opacity = 0.25;
  return result;
}
