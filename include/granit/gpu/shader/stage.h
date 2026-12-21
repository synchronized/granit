// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdint>

namespace granit::gpu {
/** 单入口指定一个阶段，绑定可见性允许组合。 */
enum class shader_stage : std::uint8_t { vertex = 1, fragment = 2, compute = 4 };
constexpr shader_stage operator|(shader_stage a, shader_stage b) noexcept {
  return static_cast<shader_stage>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}
} // namespace granit::gpu
