// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <cstdint>

namespace granit::gpu {
enum class texture_format : std::uint8_t {
  rgba8_unorm,
  bgra8_unorm,
  depth32_float,
  rgba16_float,
  none
};
/** 离屏线性颜色格式。窗口格式仍以实际表面能力为准。 */
[[nodiscard]] constexpr bool is_color_format(texture_format f) noexcept {
  return f == texture_format::rgba8_unorm || f == texture_format::bgra8_unorm ||
         f == texture_format::rgba16_float;
}

/** 深度附件格式。 */
[[nodiscard]] constexpr bool is_depth_format(texture_format format) noexcept {
  return format == texture_format::depth32_float;
}
/** 可请求的窗口格式。具体支持情况仍须查询表面能力。 */
[[nodiscard]] constexpr bool is_present_format(texture_format format) noexcept {
  return format == texture_format::rgba8_unorm || format == texture_format::bgra8_unorm;
}
/** 单个纹素的逻辑字节数，不计行对齐。无附件或未知格式返回零。 */
[[nodiscard]] constexpr std::uint32_t texture_format_size(texture_format format) noexcept {
  switch (format) {
  case texture_format::rgba8_unorm:
  case texture_format::bgra8_unorm:
  case texture_format::depth32_float:
    return 4;
  case texture_format::rgba16_float:
    return 8;
  case texture_format::none:
    return 0;
  }
  return 0;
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
