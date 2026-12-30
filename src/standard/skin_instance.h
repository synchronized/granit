// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/skin.h>

namespace granit::rendering::detail {
// 与 skin.slangh 一致。FP32 可精确表示 0 到 2^24，负号区分双帧和单帧。
constexpr caors::math::vec4_t<float> skin_instance(std::uint32_t first, std::uint32_t target,
                                                   float weight) {
  if (weight == 0)
    return {float(first & 0xffffu), float(first >> 16), 0, 1};
  return {-float((first & 0xffffffu) + 1), float(target & 0xffffffu),
          float((first >> 24) | ((target >> 24) << 8)), weight};
}
inline auto skin_instance(const joint_palette& pose) {
  return skin_instance(pose.first_joint(), pose.target_joint(), pose.weight());
}
} // namespace granit::rendering::detail
