// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/gpu/vertex_layout.h>

namespace granit::rendering {
/** 纯色仅需位置与法线。贴图需要 UV0，法线贴图还需要带手性的切线。 */
enum class forward_inputs { basic, mapped, textured, mapped_no_normal };
enum class forward_layout_issue {
  none,
  too_many_streams,
  instance_stream,
  reserved_location,
  invalid_layout,
  missing_position,
  missing_normal,
  invalid_position,
  invalid_normal,
  missing_uv,
  missing_tangent,
  invalid_uv,
  invalid_tangent
};
/** 预检标准 Forward 的逐顶点输入。只借用布局，不检查缓冲区、设备或自定义着色器。 */
[[nodiscard]] constexpr forward_layout_issue
check_forward_layout(gpu::vertex_layout layout,
                     forward_inputs inputs = forward_inputs::basic) noexcept {
  using enum forward_layout_issue;
  // 最后一条流和位置 8–15 留给实例变换。
  gpu::detail::vertex_ends ends{};
  if (layout.streams.size() >= ends.size())
    return too_many_streams;
  for (auto& stream : layout.streams)
    if (stream.per_instance)
      return instance_stream;
  bool position = false, normal = false, uv = false, tangent = false;
  for (auto& a : layout.attributes) {
    if (a.location >= 8)
      return reserved_location;
    if (a.location == 0) {
      if (a.format != gpu::vertex_format::float3)
        return invalid_position;
      position = true;
    }
    if (a.location == 1) {
      if (a.format != gpu::vertex_format::float3)
        return invalid_normal;
      normal = true;
    }
    if (inputs != forward_inputs::basic && a.location == 2) {
      if (a.format != gpu::vertex_format::float2)
        return invalid_uv;
      uv = true;
    }
    if (inputs == forward_inputs::mapped && a.location == 3) {
      if (a.format != gpu::vertex_format::float4)
        return invalid_tangent;
      tangent = true;
    }
  }
  if (!position)
    return missing_position;
  if (!normal)
    return missing_normal;
  if (inputs != forward_inputs::basic && !uv)
    return missing_uv;
  if (inputs == forward_inputs::mapped && !tangent)
    return missing_tangent;
  return gpu::detail::valid_vertex_layout(layout, ends) ? none : invalid_layout;
}
} // namespace granit::rendering
