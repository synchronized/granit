// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

[[vk::binding(0, 0)]] RWStructuredBuffer<uint4> dest;

[numthreads(8, 1, 1)]
void main(uint3 id : SV_DispatchThreadID) {
  uint count, stride;
  dest.GetDimensions(count, stride);
  uint i = id.x;
  if (i < count)
    dest[i] = dest[i] * 3u + uint4(0, 1, 2, 3) + i * count;
}
