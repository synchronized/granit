// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <cstdint>
#include <span>

namespace granit::gpu {
enum class vertex_format : std::uint8_t { float1, float2, float3, float4, unorm8x4 };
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
struct vertex_stream_layout {
  std::uint32_t stride{};
  bool per_instance{};
  friend bool operator==(vertex_stream_layout, vertex_stream_layout) noexcept = default;
};
struct vertex_attribute {
  std::uint32_t location{}, stream{}, offset{};
  vertex_format format{};
  friend bool operator==(vertex_attribute, vertex_attribute) noexcept = default;
};
struct vertex_layout {
  std::span<const vertex_stream_layout> streams{};
  std::span<const vertex_attribute> attributes{};
};

namespace detail {
// 管线与离线预检共用范围检查。末端用于录制时校验最后一个顶点的实际读取范围。
using vertex_ends = std::array<std::uint32_t, 8>;
inline constexpr unsigned vertex_locations = 16;
[[nodiscard]] constexpr bool valid_vertex_layout(vertex_layout layout, vertex_ends& ends) noexcept {
  auto [streams, attrs] = layout;
  if (streams.size() > ends.size() || attrs.size() > vertex_locations)
    return false;
  ends.fill(0);
  unsigned used = 0;
  for (auto& a : attrs) {
    auto bytes = vertex_format_size(a.format);
    if (a.stream >= streams.size() || a.location >= vertex_locations ||
        (used & (1u << a.location)) || a.offset % 4 || !bytes)
      return false;
    auto stride = streams[a.stream].stride;
    if (stride > 2048 || stride % 4 || a.offset > stride || bytes > stride - a.offset)
      return false;
    if (ends[a.stream] < a.offset + bytes)
      ends[a.stream] = a.offset + bytes;
    used |= 1u << a.location;
  }
  for (std::size_t i = 0; i < streams.size(); ++i)
    if (!ends[i])
      return false;
  return true;
}
} // namespace detail
} // namespace granit::gpu
