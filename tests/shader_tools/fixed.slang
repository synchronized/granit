// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

[[vk::binding(0, 0)]] RWStructuredBuffer<uint> dest;

[numthreads(8, 1, 1)]
void main(uint i : SV_GroupIndex) {
  if (i < 4)
    dest[i] = dest[i] * 3u + i;
}
