// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../rendering/animation_access.h"
#include <granit/rendering/draw.h>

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
inline const joint_palette& vertex_binding(const draw_packet& packet) {
  return packet.animation ? animation_access::binding(packet.part.source) : packet.pose;
}
inline auto skin_instance(const draw_packet& packet) {
  if (!packet.animation)
    return skin_instance(packet.pose);
  const auto& sample = *packet.animation;
  auto n = packet.part.source.vertex_count();
  return skin_instance(n * sample.first, n * sample.target, sample.weight);
}
} // namespace granit::rendering::detail
