// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <granit/gpu/shader/binding.h>

namespace granit::gpu::detail {
inline constexpr std::array stages{shader_stage::vertex, shader_stage::fragment,
                                   shader_stage::compute};

constexpr bool visible(shader_stage_flags flags) {
  unsigned bits = static_cast<unsigned>(flags);
  for (auto stage : stages)
    bits &= ~static_cast<unsigned>(stage);
  return static_cast<unsigned>(flags) && !bits;
}

// 索引与 binding_limits 的预算数组一致，独立于 binding_kind 的枚举值。
constexpr unsigned category(binding_kind kind) {
  using enum binding_kind;
  switch (kind) {
  case uniform_buffer:
    return 0;
  case read_only_storage:
  case storage_buffer:
    return 1;
  case texture_2d:
    return 2;
  case sampler:
    return 3;
  }
  return 4;
}
constexpr bool valid_binding(binding_kind kind) { return category(kind) < 4; }
constexpr bool buffer_binding(binding_kind kind) { return category(kind) < 2; }
} // namespace granit::gpu::detail
