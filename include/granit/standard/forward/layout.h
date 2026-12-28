// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/math/types.h>
#include <cmath>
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
  invalid_tangent,
  invalid_transform,
  unsupported_normal_uv,
  missing_uv1,
  invalid_uv1,
  invalid_options,
  incompatible_usage
};
enum class surface_uv_set { uv0, uv1 };
/** 先缩放，再绕原点旋转（弧度），最后平移。 */
struct surface_uv {
  surface_uv_set set{};
  caors::vec2 offset{0, 0}, scale{1, 1};
  float rotation{};
};
/** 按模板槽位选择坐标，不依赖当前纹理驻留状态。 */
struct surface_uvs {
  surface_uv base_color, metallic_roughness, normal, occlusion, emission;
  [[nodiscard]] auto slots() const noexcept {
    return std::array{base_color, metallic_roughness, normal, occlusion, emission};
  }
  /** 校验模板所支持的变换。法线切线基只支持 UV0 正缩放和平移。 */
  [[nodiscard]] forward_layout_issue check(forward_inputs inputs) const noexcept {
    using enum forward_layout_issue;
    if (inputs != forward_inputs::basic && inputs != forward_inputs::mapped &&
        inputs != forward_inputs::mapped_no_normal && inputs != forward_inputs::textured)
      return invalid_layout;
    unsigned i = 0;
    for (auto& v : slots()) {
      if ((v.set != surface_uv_set::uv0 && v.set != surface_uv_set::uv1) ||
          !std::isfinite(v.offset.x) || !std::isfinite(v.offset.y) || !std::isfinite(v.scale.x) ||
          !std::isfinite(v.scale.y) || !std::isfinite(v.rotation))
        return invalid_transform;
      if (inputs == forward_inputs::basic || (inputs == forward_inputs::textured && i) ||
          (inputs == forward_inputs::mapped_no_normal && i == 2)) {
        if (v.set != surface_uv_set::uv0 || v.offset.x || v.offset.y || v.rotation ||
            v.scale.x != 1 || v.scale.y != 1)
          return invalid_transform;
      }
      ++i;
    }
    if (normal.set != surface_uv_set::uv0 || normal.rotation || normal.scale.x <= 0 ||
        normal.scale.y <= 0)
      return unsupported_normal_uv;
    return none;
  }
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
/** 离线校验逐槽坐标与网格。使用 UV1 时仍要求 UV0。 */
[[nodiscard]] inline forward_layout_issue check_forward_layout(gpu::vertex_layout layout,
                                                               forward_inputs inputs,
                                                               const surface_uvs& uv) noexcept {
  using enum forward_layout_issue;
  if (auto issue = uv.check(inputs); issue != none)
    return issue;
  if (auto issue = check_forward_layout(layout, inputs); issue != none)
    return issue;
  for (auto& slot : uv.slots())
    if (slot.set == surface_uv_set::uv1) {
      for (auto& a : layout.attributes)
        if (a.location == 4)
          return a.format == gpu::vertex_format::float2 ? none : invalid_uv1;
      return missing_uv1;
    }
  return none;
}
} // namespace granit::rendering
