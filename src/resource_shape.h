// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <bit>
#include <granit/gpu/device.h>

namespace granit::gpu::detail {
// 建图和创建设备资源共用与设备上限、内存意图无关的描述约束。
constexpr bool valid_buffer_shape(std::uint64_t bytes, buffer_usage usage) noexcept {
  constexpr auto known =
      static_cast<std::uint32_t>(buffer_usage::copy_src | buffer_usage::copy_dst |
                                 buffer_usage::uniform | buffer_usage::storage);
  auto bits = static_cast<std::uint32_t>(usage);
  return bytes && bits && !(bits & ~known);
}
constexpr bool valid_texture_shape(texture_desc d) noexcept {
  constexpr auto known =
      static_cast<std::uint32_t>(texture_usage::copy_src | texture_usage::copy_dst |
                                 texture_usage::render_attachment | texture_usage::sampled);
  auto bits = static_cast<std::uint32_t>(d.usage);
  return d.width && d.height && d.layers && d.mip_levels &&
         d.mip_levels <= static_cast<unsigned>(std::bit_width(d.width | d.height)) &&
         d.format <= texture_format::bgra8_unorm && bits && !(bits & ~known);
}
} // namespace granit::gpu::detail
