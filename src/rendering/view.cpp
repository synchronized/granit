// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <caors/math/projection.h>
#include <cmath>
#include <granit/rendering/view.h>
#include <numbers>

namespace granit::rendering {
scene_result<void> view::consume(snapshot source, const camera& c, gpu::pixel_extent output,
                                 std::optional<viewport> region) {
  namespace m = caors::math;
  constexpr auto invalid = caors::unexpected{scene_issue::invalid_view};
  if (!output.width || !output.height ||
      (region && *region != viewport{output.width, output.height}) ||
      !(c.near_distance > 0 && c.near_distance < c.far_distance) ||
      !std::isfinite(c.far_distance) || !std::isfinite(c.horizontal_shift))
    return invalid;
  auto length = m::dot(c.forward, c.forward);
  auto side = m::cross(c.forward, c.up);
  auto area_squared = m::dot(side, side);
  if (!(length > 0 && area_squared > 0) || !std::isfinite(length) || !std::isfinite(area_squared))
    return invalid;

  float aspect = float(output.width) / float(output.height);
  matrix projection{1.f};
  if (c.orthographic_height) {
    float y = *c.orthographic_height * .5f, x = y * aspect;
    if (!(y > 0 && x > 0 && std::isfinite(x)))
      return invalid;
    projection = m::orthographic_rh_zo(-x, x, -y, y, c.near_distance, c.far_distance);
    projection[3][0] = c.horizontal_shift;
  } else {
    if (!(c.vertical_fov > 0 && c.vertical_fov < std::numbers::pi_v<float>))
      return invalid;
    projection = m::perspective_rh_zo(c.vertical_fov, aspect, c.near_distance, c.far_distance);
    projection[2][0] = -c.horizontal_shift;
  }
  // 在原点构造朝向，避免远离原点时 eye + forward 舍入为 eye。
  auto basis = m::look_at_rh(caors::vec3{}, c.forward, c.up);
  basis[3] = basis * m::vec4{-c.eye.x, -c.eye.y, -c.eye.z, 1};
  auto vp = projection * basis;
  matrix inverse{};
  if (!m::try_inverse(vp, inverse))
    return invalid;
  auto status = objects_.consume(std::move(source),
                                 m::extract_frustum<m::clip_depth::zero_to_one>(vp), c.eye);
  if (status.failed())
    return status;
  camera_ = c;
  area_ = {output.width, output.height};
  vp_ = vp;
  inverse_ = inverse;
  return {};
}
} // namespace granit::rendering
