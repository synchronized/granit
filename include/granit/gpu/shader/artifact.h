// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/shader/format.h>
#include <span>
#include <string_view>
#include <type_traits>

namespace granit::gpu {
/** 只读目标代码视图。模块不选择入口或阶段。 */
class shader_code {
public:
  constexpr shader_code() noexcept = default;
  /** 零拷贝借用已验证的目标代码，不执行编译或验证。
   * SPIR-V 传入 32 位字序列，WGSL 传入 UTF-8 文本，无需终止符。
   * 调用方须保证目标设备支持该代码，并保持输入有效且不变至最后一次使用视图。
   * 直接提交模块时，输入只需保持到 request_shader_module 返回。 */
  template <shader_format target>
    requires(target == shader_format::spirv || target == shader_format::wgsl)
  [[nodiscard]] static constexpr shader_code
  from_native(std::conditional_t<target == shader_format::spirv, std::span<const std::uint32_t>,
                                 std::string_view>
                  source) noexcept {
    return {target, source.data(), source.size()};
  }

  [[nodiscard]] constexpr shader_format format() const noexcept { return format_; }
  [[nodiscard]] constexpr const void* data() const noexcept { return data_; }
  /** SPIR-V 按 32 位字计，WGSL 按 UTF-8 字节计。 */
  [[nodiscard]] constexpr std::uint64_t count() const noexcept { return count_; }

private:
  constexpr shader_code(shader_format f, const void* data, std::uint64_t count) noexcept
      : format_(f), data_(data), count_(count) {}
  shader_format format_{shader_format::invalid};
  const void* data_{};
  std::uint64_t count_{};
};
} // namespace granit::gpu
