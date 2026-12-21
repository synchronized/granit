// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/shader/artifact.h>
#include <span>
#include <string_view>

namespace granit::gpu {
/** 手动提供已验证的目标代码。无需原生 SDK，调用方负责保持输入有效。 */
struct shader_input {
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
} // namespace granit::gpu
