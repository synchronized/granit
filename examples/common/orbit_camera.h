// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <algorithm>
#include <caors/math/projection.h>
#include <cmath>
#include <numbers>

namespace granit_examples {
// 沿用旧示例的球面轨道、屏幕空间平移和包围球取景算法。角度以弧度计。
struct orbit_camera {
  using vec = caors::math::vec3_t<float>;
  static constexpr float limit = std::numbers::pi_v<float> * .5f - .01f;
  static constexpr float fov = std::numbers::pi_v<float> / 4;
  float yaw{.27f}, pitch{}, distance{};
  vec target{};
  float radius{}, home_distance{}, home_yaw{}, home_pitch{};

  void focus(float aspect) {
    float half = std::min(fov / 2, std::atan(std::tan(fov / 2) * aspect));
    home_distance = radius * 1.1f / std::sin(half);
    home_yaw = yaw;
    home_pitch = pitch;
    reset();
  }
  void reset() {
    target = {};
    yaw = home_yaw;
    pitch = home_pitch;
    distance = home_distance;
  }
  vec direction() const {
    float horizontal = std::cos(pitch);
    return {horizontal * std::sin(yaw), std::sin(pitch), horizontal * std::cos(yaw)};
  }
  void orbit(float dx, float dy, float height) {
    float scale = std::numbers::pi_v<float> / height;
    yaw = std::remainder(yaw - dx * scale, 2 * std::numbers::pi_v<float>);
    pitch = std::clamp(pitch + dy * scale, -limit, limit);
  }
  void pan(float dx, float dy, float height) {
    auto forward = -direction();
    const vec right{std::cos(yaw), 0, -std::sin(yaw)};
    auto up = caors::math::cross(right, forward);
    float scale = 2 * distance * std::tan(fov / 2) / height;
    target += (up * dy - right * dx) * scale;
    // 限制平移，避免目标点离开场景包围球后丢失全部绘制包。
    float length = std::sqrt(caors::math::dot(target, target));
    if (length > radius)
      target *= radius / length;
  }
  float nearest() const { return radius * 1.05f; }
  float farthest() const { return home_distance + radius * 3; }
  void zoom(float delta) {
    if (std::isfinite(delta))
      distance = std::clamp(distance * std::exp(-delta * .1f), nearest(), farthest());
  }
};
} // namespace granit_examples
