// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

[[vk::binding(0, 0)]] RWStructuredBuffer<uint> data;
[numthreads(1, 1, 1)]
void main() { data[0] = 7; }
