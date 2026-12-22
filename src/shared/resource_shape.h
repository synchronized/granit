// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <bit>
#include <granit/gpu/device.h>

namespace granit::gpu::detail {
enum class compression_family { none, bc, astc, etc2 };
// 格式按特性族连续排列，两个后端共享分组，不依赖原生枚举数值。
constexpr compression_family compression_of(texture_format f) noexcept {
  using enum texture_format;
  if (f >= bc1_rgba_unorm && f <= bc7_rgba_unorm_srgb)
    return compression_family::bc;
  if (f >= astc_4x4_unorm && f <= astc_12x12_unorm_srgb)
    return compression_family::astc;
  if (f >= etc2_rgb8_unorm && f <= etc2_rgba8_unorm_srgb)
    return compression_family::etc2;
  return compression_family::none;
}
// 建图和创建设备资源共用与设备上限、内存意图无关的描述约束。
constexpr bool valid_buffer_shape(std::uint64_t bytes, buffer_usage usage) noexcept {
  constexpr auto known = static_cast<std::uint32_t>(
      buffer_usage::copy_src | buffer_usage::copy_dst | buffer_usage::uniform |
      buffer_usage::storage | buffer_usage::vertex | buffer_usage::index);
  auto bits = static_cast<std::uint32_t>(usage);
  return bytes && bits && !(bits & ~known);
}
constexpr bool valid_texture_shape(texture_desc d) noexcept {
  constexpr auto known =
      static_cast<std::uint32_t>(texture_usage::copy_src | texture_usage::copy_dst |
                                 texture_usage::render_attachment | texture_usage::sampled);
  auto bits = static_cast<std::uint32_t>(d.usage);
  if (d.cube_compatible && (d.width != d.height || d.layers < 6 || !is_color_format(d.format)))
    return false;
  return d.width && d.height && d.layers && d.mip_levels &&
         d.mip_levels <= static_cast<unsigned>(std::bit_width(d.width | d.height)) &&
         (is_depth_format(d.format)
              ? bits && !(bits & ~static_cast<std::uint32_t>(texture_usage::render_attachment |
                                                             texture_usage::sampled))
              : is_color_format(d.format) && bits && !(bits & ~known));
}
constexpr bool normalize_view(texture_desc d, texture_view_desc& view) noexcept {
  auto range = [](std::uint32_t base, std::uint32_t& count, std::uint32_t limit) {
    if (base >= limit)
      return false;
    if (!count)
      count = limit - base;
    return count <= limit - base;
  };
  if (!range(view.base_mip, view.mip_count, d.mip_levels) ||
      !range(view.base_layer, view.layer_count, d.layers))
    return false;
  if (!view.dimension)
    view.dimension = view.layer_count == 1 ? view_dimension::d2 : view_dimension::d2_array;
  switch (*view.dimension) {
  case view_dimension::d2:
    return view.layer_count == 1;
  case view_dimension::d2_array:
    return true;
  case view_dimension::cube:
    return d.cube_compatible && view.layer_count == 6;
  }
  return false;
}
inline std::uint64_t texture_bytes(texture_desc d) noexcept {
  std::uint64_t total{};
  auto info = format_info(d.format);
  auto bytes = info.bytes_per_block;
  if (!bytes || !d.width || !d.height || !d.layers || d.mip_levels > 32)
    return 0;
  for (std::uint32_t i = 0; i < d.mip_levels; ++i) {
    auto blocks = std::uint64_t(1 + (d.width - 1) / info.block_width) *
                  (1 + (d.height - 1) / info.block_height);
    if (blocks > (UINT64_MAX - total) / bytes / d.layers)
      return 0;
    total += blocks * bytes * d.layers;
    d.width = d.width > 1 ? d.width / 2 : 1;
    d.height = d.height > 1 ? d.height / 2 : 1;
  }
  return total;
}
} // namespace granit::gpu::detail
