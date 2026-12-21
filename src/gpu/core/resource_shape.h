// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <bit>
#include <granit/gpu/device.h>

namespace granit::gpu::detail {
// 建图和创建设备资源共用与设备上限、内存意图无关的描述约束。
constexpr bool valid_buffer_shape(std::uint64_t bytes, buffer_usage usage) noexcept {
  constexpr auto known = static_cast<std::uint32_t>(
      buffer_usage::copy_src | buffer_usage::copy_dst | buffer_usage::uniform |
      buffer_usage::storage | buffer_usage::vertex | buffer_usage::index);
  auto bits = static_cast<std::uint32_t>(usage);
  return bytes && bits && !(bits & ~known);
}
constexpr std::uint32_t texel_bytes(texture_format f) noexcept {
  return f == texture_format::rgba16_float ? 8u : 4u;
}
constexpr bool valid_texture_shape(texture_desc d) noexcept {
  constexpr auto known =
      static_cast<std::uint32_t>(texture_usage::copy_src | texture_usage::copy_dst |
                                 texture_usage::render_attachment | texture_usage::sampled);
  auto bits = static_cast<std::uint32_t>(d.usage);
  return d.width && d.height && d.layers && d.mip_levels &&
         d.mip_levels <= static_cast<unsigned>(std::bit_width(d.width | d.height)) &&
         (d.format == texture_format::depth32_float
              ? d.usage == texture_usage::render_attachment
              : is_color_format(d.format) && bits && !(bits & ~known));
}
inline std::uint64_t texture_bytes(texture_desc d) noexcept {
  std::uint64_t total{};
  if (!d.layers || d.mip_levels > 32)
    return 0;
  for (std::uint32_t i = 0; i < d.mip_levels; ++i) {
    auto pixels = std::uint64_t(d.width) * d.height;
    auto bytes = texel_bytes(d.format);
    if (pixels > (UINT64_MAX - total) / bytes / d.layers)
      return 0;
    total += pixels * bytes * d.layers;
    d.width = d.width > 1 ? d.width / 2 : 1;
    d.height = d.height > 1 ? d.height / 2 : 1;
  }
  return total;
}
} // namespace granit::gpu::detail
