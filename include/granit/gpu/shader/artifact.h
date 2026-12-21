// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdint>

namespace granit::gpu {
/** 不透明的目标格式标识。仅用于匹配，不作为文件编号。 */
enum class shader_format : std::uint8_t {};
namespace detail {
struct shader_access;
}
/** 仅借用输入到 request_shader_module 返回。模块不选择入口或阶段。 */
class shader_code {
public:
  constexpr shader_code() noexcept = default;
  [[nodiscard]] constexpr shader_format format() const noexcept { return format_; }
  [[nodiscard]] constexpr const void* data() const noexcept { return data_; }
  /** 原生元素数量，单位由构造载荷的适配器指定。 */
  [[nodiscard]] constexpr std::uint64_t count() const noexcept { return count_; }

private:
  friend struct detail::shader_access;
  constexpr shader_code(shader_format f, const void* data, std::uint64_t count) noexcept
      : format_(f), data_(data), count_(count) {}
  shader_format format_{static_cast<shader_format>(255)};
  const void* data_{};
  std::uint64_t count_{};
};
} // namespace granit::gpu
