// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/shader/artifact.h>
#include <span>
#include <string_view>

namespace granit::gpu::detail {
// 只在后端、宿主编译实现与底层测试中构造目标代码。
struct shader_access {
  static constexpr auto spirv_format = static_cast<shader_format>(0);
  static constexpr auto wgsl_format = static_cast<shader_format>(1);
  /** 输入须为经过验证且符合目标设备功能的 SPIR-V，长度按 32 位字计。 */
  static constexpr shader_code validated_spirv(std::span<const std::uint32_t> words) noexcept {
    return {spirv_format, words.data(), words.size()};
  }
  /** UTF-8 文本，无需终止符。 */
  static constexpr shader_code wgsl(std::string_view text) noexcept {
    return {wgsl_format, text.data(), text.size()};
  }
};
} // namespace granit::gpu::detail
