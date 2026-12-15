// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

struct Pair {
  uint a;
  uint b;
};
[[vk::binding(0, 0)]] RWStructuredBuffer<Pair> data;
[numthreads(1, 1, 1)]
void main() { data[0].a = 7; }
