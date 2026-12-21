// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/shader/format.h>

namespace granit::gpu {
namespace detail {
struct shader_access;
}
/** 仅借用输入到 request_shader_module 返回。模块不选择入口或阶段。 */
class shader_code {
public:
  constexpr shader_code() noexcept = default;
  [[nodiscard]] constexpr shader_format format() const noexcept { return format_; }
  [[nodiscard]] constexpr const void* data() const noexcept { return data_; }
  /** SPIR-V 按 32 位字计，WGSL 按 UTF-8 字节计。 */
  [[nodiscard]] constexpr std::uint64_t count() const noexcept { return count_; }

private:
  friend struct detail::shader_access;
  constexpr shader_code(shader_format f, const void* data, std::uint64_t count) noexcept
      : format_(f), data_(data), count_(count) {}
  shader_format format_{shader_format::invalid};
  const void* data_{};
  std::uint64_t count_{};
};
} // namespace granit::gpu
