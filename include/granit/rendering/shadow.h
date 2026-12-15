// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/lighting.h>
#include <granit/rendering/scene.h>

namespace granit::rendering {
/** 距离以米计。指定正交全高时忽略透视垂直视场角（弧度）。 */
struct shadow_camera {
  caors::math::vec3_t<float> eye{}, forward{0, 0, -1}, up{0, 1, 0};
  float aspect{1}, near_distance{0.1f}, far_distance{1000}, vertical_fov{1};
  std::optional<float> orthographic_height;
};
/** 每级方形纹理边长。方向光使用 1–4 级，聚光固定一级。 */
struct shadow_settings {
  std::uint32_t resolution{2048}, cascade_count{4};
  float distance{150};
};
struct shadow_layer {
  caors::math::mat4_t<float> view_projection;
  float near_distance, far_distance;
  view casters;
};
/** 独立生成光源视图并持有快照。失败不发布部分级联。 */
class shadow_plan {
  friend class shadow_cache;
  float4 axis_{}, source_{}, direction_{}, cone_{};
  std::vector<shadow_layer> layers_;
  std::uint32_t resolution_;
  explicit shadow_plan(std::uint32_t resolution) : resolution_(resolution) {}
  scene_result<void> append(const snapshot&, caors::math::vec3_t<float>, caors::math::mat4_t<float>,
                            float, float);

public:
  /** 按相机前向深度由近到远划分，拒绝无效投影、光源和质量设置。 */
  [[nodiscard]] static scene_result<shadow_plan>
  directional(const snapshot&, const shadow_camera&, directional_light, shadow_settings = {});
  /** 按光源前向深度裁剪。观察位置仅用于选择驻留 LOD。 */
  [[nodiscard]] static scene_result<shadow_plan>
  spot(const snapshot&, caors::math::vec3_t<float> eye, spot_light, shadow_settings = {});
  /** 借用至计划赋值或析构。 */
  [[nodiscard]] std::span<const shadow_layer> layers() const noexcept { return layers_; }
  [[nodiscard]] std::uint32_t resolution() const noexcept { return resolution_; }
};
/** 不可变的设备结果，副本保活所有级联，不占用场景快照槽。 */
class shadow_maps {
  friend class shadow_cache;
  friend class opaque_request;
  struct data {
    std::array<float4, 20> rows{};
    float4 source{}, direction{}, cone{};
    std::vector<gpu::texture_view> views;
  };
  std::shared_ptr<const data> data_;
  explicit shadow_maps(std::shared_ptr<const data> d) : data_(std::move(d)) {}
};
/** 每个投影光源和视图独占一个缓存。设备线程串行调用。 */
class shadow_cache {
  struct state;
  std::unique_ptr<state> state_;
  material_result<bool> advance(const gpu::device&);

public:
  shadow_cache();
  ~shadow_cache();
  shadow_cache(shadow_cache&&) noexcept;
  shadow_cache& operator=(shadow_cache&&) noexcept;
  /** 复制所需数据，替换在途等待。返回 true 表示命中已完成的结果。 */
  [[nodiscard]] material_result<bool> begin(const gpu::device&, const shadow_plan&,
                                            gpu::shader_library);
  /** 空表示等待宿主推进。成功结果可重复获取，失败后需重新开始。 */
  [[nodiscard]] std::optional<material_result<shadow_maps>> poll(const gpu::device&);
  /** 原地修改几何内容后须调用。不会撤销已提交的 GPU 工作。 */
  void invalidate() noexcept;
};
} // namespace granit::rendering
