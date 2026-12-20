// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 只由深度相等决定覆盖，不能再次使用裁剪条件。
struct Surface {
  float4 opacity;
};
[[vk::binding(0, 0)]] ConstantBuffer<Surface> surface;
float4 main() : SV_Target0 {
  return surface.opacity;
}
