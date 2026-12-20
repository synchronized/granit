// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/scene.h>

namespace granit::rendering {
/** 右手相机。距离以米计，正交全高优先于透视垂直视场角（弧度）。 */
struct camera {
  caors::vec3 eye{}, forward{0, 0, -1}, up{0, 1, 0};
  float near_distance{0.1f}, far_distance{1000}, vertical_fov{1};
  std::optional<float> orthographic_height{};
  float horizontal_shift{}; ///< 光轴在 NDC 中的横坐标，正值使画面右移。
};

/** 输出像素区域。当前仅接受覆盖整个目标的视口。 */
struct viewport {
  std::uint32_t width{}, height{}, x{}, y{};
  bool operator==(const viewport&) const = default;
};

/** 单线程更新的场景观察。查询结果借用至下一次成功更新或销毁。 */
class view {
  using matrix = caors::math::mat4_t<float>;
  camera camera_{};
  viewport area_{};
  matrix vp_{1.f}, inverse_{1.f};
  visibility objects_;

public:
  /** 默认铺满输出。无效相机、空尺寸或非全幅区域返回 invalid_view，失败保留旧结果。 */
  [[nodiscard]] scene_result<void> consume(snapshot, const camera&, gpu::pixel_extent output,
                                           std::optional<viewport> region = {});
  /** 首次更新前 objects().source() 为空，观察参数尚不可用于绘制。 */
  [[nodiscard]] const visibility& objects() const noexcept { return objects_; }
  [[nodiscard]] const camera& viewpoint() const noexcept { return camera_; }
  [[nodiscard]] viewport area() const noexcept { return area_; }
  [[nodiscard]] const matrix& view_projection() const noexcept { return vp_; }
  [[nodiscard]] const matrix& inverse_view_projection() const noexcept { return inverse_; }
};
} // namespace granit::rendering
