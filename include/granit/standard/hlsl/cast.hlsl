// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 深度附件负责最近面选择。保留透明黑作为无投影物标记。
float4 main(float4 position : SV_Position) : SV_Target0 {
  uint z = (uint)round(saturate(position.z) * 16777215.0);
  return float4(float3(z >> 16, (z >> 8) & 255u, z & 255u) / 255.0, 1.0);
}
