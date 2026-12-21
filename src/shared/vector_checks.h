// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cmath>
#include <limits>

namespace granit::rendering::detail {
// 紧凑向量通过分量索引访问，不依赖跨成员的指针运算。
inline bool finite_components(const auto& v, float minimum = std::numeric_limits<float>::lowest()) {
  for (int i = 0; i < v.length(); ++i)
    if (!std::isfinite(v[i]) || v[i] < minimum)
      return false;
  return true;
}
} // namespace granit::rendering::detail
