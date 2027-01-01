// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "granit/standard/slang/effects.slangh"

[[vk::binding(0,0)]] Texture2D<float4> source_image;
[[vk::binding(1,0)]] cbuffer Settings { float4 settings[1]; };

// 显式声明可由标准窗口编码器等价执行该曲线。
[SpecializationConstant] const int granit_standard_filmic = 1;
float4 main(float4 position : SV_Position) : SV_Target0 {
  float4 c = source_image.Load(int3(int2(position.xy),0));
  return granit_standard_filmic != 0 ? granit_filmic(c, settings[0].x) : c;
}
