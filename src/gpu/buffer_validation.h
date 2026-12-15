// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <granit/gpu/device.h>

namespace granit::gpu::detail {

// 先实现离屏传输需要的两项许可。Buffer 的字节容量本身不要求复制对齐。
enum class buffer_usage : std::uint32_t { copy_src = 1, copy_dst = 2 };
constexpr buffer_usage operator|(buffer_usage a, buffer_usage b) noexcept {
  return static_cast<buffer_usage>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
}
struct buffer_desc {
  std::uint64_t size{};
  buffer_usage usage{};
};

[[nodiscard]] constexpr caors::errc validate_buffer(buffer_desc desc,
                                                    device_limits limits) noexcept {
  constexpr auto known =
      static_cast<std::uint32_t>(buffer_usage::copy_src | buffer_usage::copy_dst);
  auto bits = static_cast<std::uint32_t>(desc.usage);
  if (!desc.size || !bits || (bits & ~known))
    return caors::errc::invalid_argument;
  if (desc.size > limits.max_buffer_size)
    return caors::errc::unsupported;
  return caors::errc::success;
}

// 只用于已校验描述的非空复制区间。先比较偏移再减，防止端点溢出。
[[nodiscard]] constexpr bool allows_copy(buffer_desc desc, buffer_usage direction,
                                         std::uint64_t offset, std::uint64_t bytes) noexcept {
  if (direction != buffer_usage::copy_src && direction != buffer_usage::copy_dst)
    return false;
  return (desc.usage | direction) == desc.usage && bytes && offset % 4 == 0 && bytes % 4 == 0 &&
         offset <= desc.size && bytes <= desc.size - offset;
}
} // namespace granit::gpu::detail
