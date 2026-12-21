// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdint>

namespace granit::gpu {
/** 单个着色器入口的执行阶段。 */
enum class shader_stage : std::uint8_t { vertex = 1, fragment = 2, compute = 4 };

/** 绑定可见的阶段集合。单阶段可直接用于绑定，集合不能作为入口阶段。 */
class shader_stage_flags {
public:
  constexpr shader_stage_flags() noexcept = default;
  constexpr shader_stage_flags(shader_stage stage) noexcept
      : bits_(static_cast<std::uint8_t>(stage)) {}
  /** 判断绑定是否对指定阶段可见。 */
  [[nodiscard]] constexpr bool contains(shader_stage stage) const noexcept {
    return (bits_ & static_cast<std::uint8_t>(stage)) != 0;
  }
  constexpr explicit operator unsigned() const noexcept { return bits_; }
  constexpr bool operator==(const shader_stage_flags&) const noexcept = default;
  friend constexpr shader_stage_flags operator|(shader_stage_flags a,
                                                shader_stage_flags b) noexcept {
    a.bits_ |= b.bits_;
    return a;
  }

private:
  std::uint8_t bits_{};
};
constexpr shader_stage_flags operator|(shader_stage a, shader_stage b) noexcept {
  return shader_stage_flags{a} | shader_stage_flags{b};
}
} // namespace granit::gpu
