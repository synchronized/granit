// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <bit>
#include <caors/background/module_service.h>

namespace viewer_decoder {
namespace bg = caors::background;
// 宿主仅对数据错误跳过当前图像，协议错误或内存不足须终止会话。
enum failure : std::uint32_t {
  invalid_request = 1,
  decode_failed,
  invalid_shape,
  allocation_failed
};
enum class usage : unsigned { color = 1, data = 2, normal = 4 };
inline constexpr usage channels[]{usage::color, usage::data, usage::normal};
constexpr unsigned bit(usage kind) { return static_cast<unsigned>(kind); }
struct shape {
  std::uint32_t width, height;
  bool valid() const noexcept { return width && height && width <= 8192 && height <= 8192; }
  std::size_t size() const noexcept { return std::size_t(width) * height * 4; }
  shape next() const noexcept { return {width > 1 ? width / 2 : 1, height > 1 ? height / 2 : 1}; }
  unsigned levels() const noexcept { return std::bit_width(width | height); }
  std::size_t tail_size() const noexcept {
    std::size_t bytes = 0;
    for (auto s = *this; s.width > 1 || s.height > 1;) {
      s = s.next();
      bytes += s.size();
    }
    return bytes;
  }
  // 基础级只存一次。各用途的后续级别按位从低到高紧密排列。
  std::size_t payload(unsigned mask) const noexcept {
    return size() + std::popcount(mask) * tail_size();
  }
};
struct header {
  shape dimensions;
  std::uint32_t mip_us;
};
// 8192 方图的三个缩小链合计不超过一个基础级。请求末字节标记所需的链。
inline constexpr auto max_output = (512u << 20) + sizeof(header);
inline constexpr bg::owned_operation_spec decode{"decode", (512u << 20) + 1, max_output};
inline constexpr bg::operation_spec bake{"bake", 512u << 20, 128u << 10};
inline constexpr bg::operation_spec inspect{"inspect", 512u << 20, 1u << 20};
inline constexpr bg::operation_spec mesh{"mesh", 768u << 20, 512u << 20};
using computed = caors::result<std::size_t, std::uint32_t>;
computed environment(std::span<const std::byte>, std::span<std::byte>) noexcept;
computed dependencies(std::span<const std::byte>, std::span<std::byte>) noexcept;
computed geometry(std::span<const std::byte>, std::span<std::byte>) noexcept;
struct module final : bg::compute_module<"viewer_decoder", decode, bake, inspect, mesh> {
  static const bindings implementations;
};
} // namespace viewer_decoder
