// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "leaf.slang"

// 当前图形管线要求一个颜色输出。保留原入口的丢弃行为，由后续等深绘制验证覆盖。
[shader("fragment")]
float4 probeCoverage(Varyings input) : SV_Target
{
#if defined(DEPTH_PASS)
  depthFS(input);
#elif defined(SHADOW_PASS)
  shadowFS(input);
#else
#error Missing depth or shadow program
#endif
  return float4(0.0, 0.0, 0.0, 1.0);
}
