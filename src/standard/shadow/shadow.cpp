// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <caors/math/projection.h>
#include <cmath>
#include <granit/standard/shadow/shadow.h>
#include <numbers>

namespace granit::rendering {
namespace {
namespace m = caors::math;
using vec = m::vec3_t<float>;
using matrix = m::mat4_t<float>;
constexpr auto invalid = caors::unexpected{scene_issue::invalid_view};
bool quality(shadow_settings s) {
  return s.resolution >= 8 && s.resolution <= 16384 && s.distance > 0 &&
         std::isfinite(s.distance) && s.depth_bias >= 0 && s.depth_bias < 1;
}
std::optional<vec> direction(vec eye, light source) {
  auto data = forward_lighting::pack(eye, {&source, 1});
  if (data.failed())
    return {};
  auto row = data.value().values()[2];
  return vec{row[0], row[1], row[2]};
}
matrix orientation(vec dir) {
  return m::look_at_rh({}, dir, std::abs(dir.y) > 0.95f ? vec{1, 0, 0} : vec{0, 1, 0});
}
// 用场景沿光线方向的最小投影扩展近端，保留相机背后可能遮挡接收面的物体。
float caster_start(const snapshot& source, vec dir) {
  float start = std::numeric_limits<float>::infinity();
  for (auto& row : source.objects()) {
    auto& bounds = row.value.bounds;
    if (auto* ball = std::get_if<m::sphere>(&bounds))
      start = std::min(start, m::dot(ball->center, dir) - ball->radius);
    else {
      auto& box = std::get<m::aabb>(bounds);
      vec corner{dir.x < 0 ? box.max.x : box.min.x, dir.y < 0 ? box.max.y : box.min.y,
                 dir.z < 0 ? box.max.z : box.min.z};
      start = std::min(start, m::dot(corner, dir));
    }
  }
  return start;
}
}
scene_result<void> shadow_plan::append(const snapshot& source, vec eye, matrix vp, float a, float b,
                                       std::optional<float> caster_end) {
  if (!(a < b))
    return invalid;
  for (int c = 0; c < 4; ++c)
    for (int r = 0; r < 4; ++r)
      if (!std::isfinite(vp[c][r]))
        return invalid;
  visibility layer;
  auto clip = m::extract_frustum<m::clip_depth::zero_to_one>(vp);
  if (caster_end)
    clip.far_plane.distance = std::min(clip.far_plane.distance, *caster_end);
  auto status = layer.consume(source, clip, eye);
  if (status.failed())
    return caors::unexpected{status.error()};
  layers_.push_back({vp, a, b, std::move(layer)});
  return {};
}
scene_result<shadow_plan> shadow_plan::directional(const snapshot& source,
                                                   const shadow_camera& camera,
                                                   directional_light sun, shadow_settings s) {
  auto dir = direction(camera.eye, sun);
  float first = camera.near_distance, last = std::min(camera.far_distance, s.distance);
  auto height = camera.orthographic_height;
  auto length = m::dot(camera.forward, camera.forward);
  auto side = m::cross(camera.forward, camera.up);
  auto area = m::dot(side, side);
  if (!dir || !quality(s) || !s.cascade_count || s.cascade_count > 4 ||
      !(first > 0 && first < last && camera.aspect > 0 && length > 0 && area > 0) ||
      !std::isfinite(length) || !std::isfinite(area) ||
      (height ? !(*height > 0)
              : !(camera.vertical_fov > 0 && camera.vertical_fov < std::numbers::pi_v<float>)))
    return invalid;
  auto axis = camera.forward / std::sqrt(length);
  auto basis = orientation(*dir);
  float start = caster_start(source, *dir);
  const float axial = std::abs(m::dot(axis, *dir));
  const auto transverse = m::cross(axis, *dir);
  const float radial = std::sqrt(m::dot(transverse, transverse));
  shadow_plan result(s);
  result.axis_ = {axis.x, axis.y, axis.z, -m::dot(camera.eye, axis)};
  result.direction_ = {dir->x, dir->y, dir->z, 0};
  float a = first;
  for (std::uint32_t i = 1; i <= s.cascade_count; ++i) {
    float t = float(i) / float(s.cascade_count);
    float b = std::lerp(first, last, t);
    if (!height && i < s.cascade_count)
      b = float((double(b) + first * std::pow(double(last) / first, double(t))) * 0.5);
    float half = (b - a) * 0.5f;
    auto center = camera.eye + axis * (a + half);
    auto local = basis * m::vec4{center.x, center.y, center.z, 1};
    float y = height ? *height * 0.5f : b * std::tan(camera.vertical_fov * 0.5f);
    float radius = std::hypot(half, y, y * camera.aspect);
    // 两侧各留两个纹素，吸收中心取整和 3×3 过滤的偏移。
    float step = 2 * radius / float(s.resolution - 4);
    if (!(step > 0 && std::isfinite(step)))
      return invalid;
    float extent = step * float(s.resolution) * 0.5f;
    auto snap = [step](float x) { return std::round(x / step) * step; };
    auto light_view = basis;
    light_view[3][0] = -snap(local.x);
    light_view[3][1] = -snap(local.y);
    float near_z = std::min(start, -local.z - radius) - step;
    float far_z = -local.z + radius + step;
    light_view[3][2] = near_z;
    auto projection = m::orthographic_rh_zo(-extent, extent, -extent, extent, 0, far_z - near_z);
    // 接收区域沿光线的半径由轴向半深和横截面半对角线投影共同限定。
    // 只收紧投影物的远裁面，保留上游遮挡物和原有贴图矩阵、深度偏移。
    const float reach = axial * half + radial * std::hypot(y, y * camera.aspect);
    const float caster_end = -local.z + reach + step;
    auto status = result.append(source, camera.eye, projection * light_view, a, b, caster_end);
    if (status.failed())
      return caors::unexpected{status.error()};
    a = b;
  }
  return result;
}
scene_result<shadow_plan> shadow_plan::spot(const snapshot& source, vec eye, spot_light lamp,
                                            shadow_settings s) {
  auto dir = direction(eye, lamp);
  if (!dir || !quality(s) || lamp.outer >= std::numbers::pi_v<float> / 2)
    return invalid;
  float far_z = std::min(s.distance, lamp.source.range.value_or(s.distance));
  float near_z = std::min(0.01f, far_z * 0.01f);
  if (!(near_z > 0))
    return invalid;
  auto basis = orientation(*dir);
  auto p = lamp.source.position;
  basis[3] = basis * m::vec4{-p.x, -p.y, -p.z, 1};
  auto projection = m::perspective_rh_zo(2 * lamp.outer, 1, near_z, far_z);
  shadow_plan result(s);
  result.axis_ = {dir->x, dir->y, dir->z, -m::dot(p, *dir)};
  result.source_ = {p.x, p.y, p.z, 2};
  result.direction_ = {dir->x, dir->y, dir->z, lamp.source.range.value_or(0)};
  result.cone_ = {std::cos(lamp.inner), std::cos(lamp.outer), 0, 0};
  auto status = result.append(source, eye, projection * basis, near_z, far_z);
  if (status.failed())
    return caors::unexpected{status.error()};
  return result;
}
} // namespace granit::rendering
