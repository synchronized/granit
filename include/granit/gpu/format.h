// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/base/result.h>
#include <cstdint>

namespace granit::gpu {
enum class texture_format : std::uint8_t {
  rgba8_unorm,
  bgra8_unorm,
  depth32_float,
  rgba16_float,
  none,
  r8_unorm,
  rg8_unorm,
  rgba8_unorm_srgb,
  bc1_rgba_unorm,
  bc1_rgba_unorm_srgb,
  bc3_rgba_unorm,
  bc3_rgba_unorm_srgb,
  bc5_rg_unorm,
  bc7_rgba_unorm,
  bc7_rgba_unorm_srgb,
  astc_4x4_unorm,
  astc_4x4_unorm_srgb,
  astc_5x4_unorm,
  astc_5x4_unorm_srgb,
  astc_5x5_unorm,
  astc_5x5_unorm_srgb,
  astc_6x5_unorm,
  astc_6x5_unorm_srgb,
  astc_6x6_unorm,
  astc_6x6_unorm_srgb,
  astc_8x5_unorm,
  astc_8x5_unorm_srgb,
  astc_8x6_unorm,
  astc_8x6_unorm_srgb,
  astc_8x8_unorm,
  astc_8x8_unorm_srgb,
  astc_10x5_unorm,
  astc_10x5_unorm_srgb,
  astc_10x6_unorm,
  astc_10x6_unorm_srgb,
  astc_10x8_unorm,
  astc_10x8_unorm_srgb,
  astc_10x10_unorm,
  astc_10x10_unorm_srgb,
  astc_12x10_unorm,
  astc_12x10_unorm_srgb,
  astc_12x12_unorm,
  astc_12x12_unorm_srgb,
  etc2_rgb8_unorm,
  etc2_rgb8_unorm_srgb,
  etc2_rgb8a1_unorm,
  etc2_rgb8a1_unorm_srgb,
  etc2_rgba8_unorm,
  etc2_rgba8_unorm_srgb,
};

/** 每个存储块覆盖的纹素范围。普通格式按 1×1 块描述。 */
struct texture_format_info {
  std::uint32_t block_width, block_height, bytes_per_block;
  bool compressed, srgb;
};

namespace detail {
constexpr texture_format_info format_info(texture_format f) noexcept {
  switch (f) {
  case texture_format::rgba8_unorm:
  case texture_format::bgra8_unorm:
  case texture_format::depth32_float:
    return {1, 1, 4, false, false};
  case texture_format::rgba16_float:
    return {1, 1, 8, false, false};
  case texture_format::r8_unorm:
    return {1, 1, 1, false, false};
  case texture_format::rg8_unorm:
    return {1, 1, 2, false, false};
  case texture_format::rgba8_unorm_srgb:
    return {1, 1, 4, false, true};
  case texture_format::bc1_rgba_unorm:
    return {4, 4, 8, true, false};
  case texture_format::bc1_rgba_unorm_srgb:
    return {4, 4, 8, true, true};
  case texture_format::bc3_rgba_unorm:
    return {4, 4, 16, true, false};
  case texture_format::bc3_rgba_unorm_srgb:
    return {4, 4, 16, true, true};
  case texture_format::bc5_rg_unorm:
    return {4, 4, 16, true, false};
  case texture_format::bc7_rgba_unorm:
    return {4, 4, 16, true, false};
  case texture_format::bc7_rgba_unorm_srgb:
    return {4, 4, 16, true, true};
  case texture_format::astc_4x4_unorm:
    return {4, 4, 16, true, false};
  case texture_format::astc_4x4_unorm_srgb:
    return {4, 4, 16, true, true};
  case texture_format::astc_5x4_unorm:
    return {5, 4, 16, true, false};
  case texture_format::astc_5x4_unorm_srgb:
    return {5, 4, 16, true, true};
  case texture_format::astc_5x5_unorm:
    return {5, 5, 16, true, false};
  case texture_format::astc_5x5_unorm_srgb:
    return {5, 5, 16, true, true};
  case texture_format::astc_6x5_unorm:
    return {6, 5, 16, true, false};
  case texture_format::astc_6x5_unorm_srgb:
    return {6, 5, 16, true, true};
  case texture_format::astc_6x6_unorm:
    return {6, 6, 16, true, false};
  case texture_format::astc_6x6_unorm_srgb:
    return {6, 6, 16, true, true};
  case texture_format::astc_8x5_unorm:
    return {8, 5, 16, true, false};
  case texture_format::astc_8x5_unorm_srgb:
    return {8, 5, 16, true, true};
  case texture_format::astc_8x6_unorm:
    return {8, 6, 16, true, false};
  case texture_format::astc_8x6_unorm_srgb:
    return {8, 6, 16, true, true};
  case texture_format::astc_8x8_unorm:
    return {8, 8, 16, true, false};
  case texture_format::astc_8x8_unorm_srgb:
    return {8, 8, 16, true, true};
  case texture_format::astc_10x5_unorm:
    return {10, 5, 16, true, false};
  case texture_format::astc_10x5_unorm_srgb:
    return {10, 5, 16, true, true};
  case texture_format::astc_10x6_unorm:
    return {10, 6, 16, true, false};
  case texture_format::astc_10x6_unorm_srgb:
    return {10, 6, 16, true, true};
  case texture_format::astc_10x8_unorm:
    return {10, 8, 16, true, false};
  case texture_format::astc_10x8_unorm_srgb:
    return {10, 8, 16, true, true};
  case texture_format::astc_10x10_unorm:
    return {10, 10, 16, true, false};
  case texture_format::astc_10x10_unorm_srgb:
    return {10, 10, 16, true, true};
  case texture_format::astc_12x10_unorm:
    return {12, 10, 16, true, false};
  case texture_format::astc_12x10_unorm_srgb:
    return {12, 10, 16, true, true};
  case texture_format::astc_12x12_unorm:
    return {12, 12, 16, true, false};
  case texture_format::astc_12x12_unorm_srgb:
    return {12, 12, 16, true, true};
  case texture_format::etc2_rgb8_unorm:
    return {4, 4, 8, true, false};
  case texture_format::etc2_rgb8_unorm_srgb:
    return {4, 4, 8, true, true};
  case texture_format::etc2_rgb8a1_unorm:
    return {4, 4, 8, true, false};
  case texture_format::etc2_rgb8a1_unorm_srgb:
    return {4, 4, 8, true, true};
  case texture_format::etc2_rgba8_unorm:
    return {4, 4, 16, true, false};
  case texture_format::etc2_rgba8_unorm_srgb:
    return {4, 4, 16, true, true};
  default:
    return {};
  }
}
} // namespace detail

/** 无设备查询。未知格式和 none 返回 invalid_argument。 */
[[nodiscard]] inline caors::result<texture_format_info>
describe_texture_format(texture_format format) noexcept {
  auto info = detail::format_info(format);
  if (!info.bytes_per_block)
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return info;
}

/** 颜色格式含块压缩格式，附件用途须另行检查。 */
[[nodiscard]] constexpr bool is_color_format(texture_format f) noexcept {
  return f != texture_format::depth32_float && detail::format_info(f).bytes_per_block != 0;
}

/** 深度附件格式。 */
[[nodiscard]] constexpr bool is_depth_format(texture_format format) noexcept {
  return format == texture_format::depth32_float;
}
/** 可请求的窗口格式。具体支持情况仍须查询表面能力。 */
[[nodiscard]] constexpr bool is_present_format(texture_format format) noexcept {
  return format == texture_format::rgba8_unorm || format == texture_format::bgra8_unorm;
}
/** 单个纹素字节数。块压缩、无附件和未知格式返回零。 */
[[nodiscard]] constexpr std::uint32_t texture_format_size(texture_format format) noexcept {
  auto info = detail::format_info(format);
  return info.compressed ? 0 : info.bytes_per_block;
}

enum class vertex_format : std::uint8_t { float1, float2, float3, float4, unorm8x4 };
enum class index_format : std::uint8_t { uint16, uint32 };
/** 单个顶点属性的字节数，未知格式返回零。 */
[[nodiscard]] constexpr std::uint32_t vertex_format_size(vertex_format format) noexcept {
  switch (format) {
  case vertex_format::float1:
  case vertex_format::unorm8x4:
    return 4;
  case vertex_format::float2:
    return 8;
  case vertex_format::float3:
    return 12;
  case vertex_format::float4:
    return 16;
  }
  return 0;
}
/** 单个索引的字节数，未知格式返回零。 */
[[nodiscard]] constexpr std::uint32_t index_format_size(index_format format) noexcept {
  switch (format) {
  case index_format::uint16:
    return 2;
  case index_format::uint32:
    return 4;
  }
  return 0;
}
} // namespace granit::gpu
