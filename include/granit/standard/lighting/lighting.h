// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/math/geometry.h>
#include <granit/rendering/material.h>

namespace granit::rendering {
/** 世界坐标和距离以米计，方向为光线传播方向，颜色为线性 sRGB 乘数。 */
struct directional_light {
  caors::math::vec3_t<float> direction{0, 0, -1};
  float lux = 1;
  float3 color{1, 1, 1};
};
struct point_light {
  caors::math::vec3_t<float> position{};
  float candela = 1;
  std::optional<float> range;
  float3 color{1, 1, 1};
};
/** 半角以弧度计，内角可为零，外角最大为 π/2。 */
struct spot_light {
  point_light source;
  caors::math::vec3_t<float> direction{0, 0, -1};
  float inner = 0, outer = 0.78539816f;
};
using light = std::variant<directional_light, point_light, spot_light>;
enum class light_issue {
  capacity,
  invalid_eye,
  invalid_color,
  invalid_intensity,
  invalid_position,
  invalid_direction,
  invalid_range,
  invalid_cone
};
/** 标准前向光照的一份只读视图常量，不含材质和设备引用。 */
class forward_lighting {
public:
  static constexpr std::size_t capacity = 16;
  static constexpr std::size_t rows = 1 + 4 * capacity;
  /** 复制光源、归一化方向，拒绝超限和非有限参数。 */
  [[nodiscard]] static caors::result<forward_lighting, light_issue>
  pack(caors::math::vec3_t<float> eye, std::span<const light> lights);
  /** 借用至对象修改或销毁。每行 16 字节，未用行全零。 */
  [[nodiscard]] std::span<const float4, rows> values() const noexcept { return rows_; }

private:
  forward_lighting() = default;
  std::array<float4, rows> rows_{};
};
} // namespace granit::rendering
