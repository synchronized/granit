// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

[[vk::binding(0, 0)]] RWStructuredBuffer<uint> scalars;
[[vk::binding(1, 0)]] RWStructuredBuffer<float2> pairs;

[numthreads(1, 1, 1)]
void main() {
  scalars[0] = 7;
  pairs[0] = float2(1, 2);
}
