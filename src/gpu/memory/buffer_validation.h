// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once

#include <granit/gpu/device.h>

namespace granit::gpu::detail {

using granit::gpu::buffer_desc;
using granit::gpu::buffer_usage;
[[nodiscard]] constexpr caors::errc validate_buffer(buffer_desc desc,
                                                    device_limits limits) noexcept {
  constexpr auto known =
      static_cast<std::uint32_t>(buffer_usage::copy_src | buffer_usage::copy_dst |
                                 buffer_usage::uniform | buffer_usage::storage);
  auto bits = static_cast<std::uint32_t>(desc.usage);
  if (!desc.size || !bits || (bits & ~known))
    return caors::errc::invalid_argument;
  if (desc.memory > memory_intent::readback ||
      (desc.require_mapping && desc.memory != memory_intent::upload &&
       desc.memory != memory_intent::readback))
    return caors::errc::invalid_argument;
  if (desc.require_mapping &&
      !((desc.memory == memory_intent::upload && desc.usage == buffer_usage::copy_src) ||
        (desc.memory == memory_intent::readback && desc.usage == buffer_usage::copy_dst)))
    return caors::errc::unsupported;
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
