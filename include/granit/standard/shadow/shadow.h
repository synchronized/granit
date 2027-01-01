// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <granit/rendering/pipeline.h>
#include <granit/standard/lighting/lighting.h>
#include <optional>

namespace granit::rendering {
class opaque_request;
namespace detail {
struct shadow_draw_source;
}
/** 距离以米计。指定正交全高时忽略透视垂直视场角（弧度）。 */
struct shadow_camera {
  caors::vec3 eye{}, forward{0, 0, -1}, up{0, 1, 0};
  float aspect{1}, near_distance{0.1f}, far_distance{1000}, vertical_fov{1};
  std::optional<float> orthographic_height;
};
/** 每级方形纹理边长。方向光使用 1–4 级，聚光固定一级。 */
struct shadow_settings {
  std::uint32_t resolution{2048}, cascade_count{4};
  float distance{150};
  float depth_bias{0.0005f}; ///< 接收端归一化投影深度偏移，范围 [0, 1)。
};
struct shadow_layer {
  caors::math::mat4_t<float> view_projection;
  float near_distance, far_distance;
  visibility casters;
};
/** 独立生成光源视图并持有快照。失败不发布部分级联。 */
class shadow_plan {
  friend class shadow_cache;
  caors::vec4 axis_{}, source_{}, direction_{}, cone_{};
  caors::vector<shadow_layer> layers_;
  std::uint32_t resolution_;
  float depth_bias_;
  explicit shadow_plan(shadow_settings s) : resolution_(s.resolution), depth_bias_(s.depth_bias) {}
  scene_result<void> append(const snapshot&, caors::vec3, caors::math::mat4_t<float>, float, float,
                            std::optional<float> caster_end = {});

public:
  /** 按相机前向深度由近到远划分，拒绝无效投影、光源和质量设置。 */
  [[nodiscard]] static scene_result<shadow_plan>
  directional(const snapshot&, const shadow_camera&, directional_light, shadow_settings = {});
  /** 按光源前向深度裁剪。观察位置仅用于选择驻留 LOD。 */
  [[nodiscard]] static scene_result<shadow_plan> spot(const snapshot&, caors::vec3 eye, spot_light,
                                                      shadow_settings = {});
  /** 借用至计划赋值或析构。 */
  [[nodiscard]] std::span<const shadow_layer> layers() const noexcept { return layers_; }
  [[nodiscard]] std::uint32_t resolution() const noexcept { return resolution_; }
};
/** 自定义接收端的一层阴影数据。图像为 RGBA8 编码深度，视图借用自 shadow_maps。
 * 将世界坐标的齐次向量与 distance_axis 点乘，按从近到远的区间选择第一层。 */
struct shadow_sample {
  gpu::texture_view_ref view;
  caors::mat4 view_projection;
  caors::vec4 distance_axis;
  float near_distance, far_distance, depth_bias;
  std::uint32_t resolution;
};
/** 准备完成的阴影特性，在接收特性前登记，副本保活所有级联，不占用场景快照槽。 */
class shadow_maps {
  friend class shadow_cache;
  friend class opaque_request;
  struct prepared;
  struct data {
    key<caors::vector<render_graph::version>> output;
    std::shared_ptr<prepared> passes;
    std::array<caors::vec4, 20> rows{};
    caors::vec4 source{}, direction{}, cone{};
    caors::vector<gpu::texture_view> views;
    std::shared_ptr<gpu::sampler> comparison;
  };
  std::shared_ptr<const data> data_;
  explicit shadow_maps(std::shared_ptr<const data> d) : data_(std::move(d)) {}

public:
  /** 绑定前按层取样，越界或已移出时返回空。图构建时仍须声明对应版本的读取。 */
  [[nodiscard]] std::optional<shadow_sample> sample(std::size_t index) const noexcept;
  /** 借用至本次建图结束。尚未登记或来自另一张黑板时返回空范围。 */
  [[nodiscard]] std::span<const render_graph::version> outputs(const blackboard&) const noexcept;
  /** 在主图导入贴图，按需写入。副本共享同一黑板键。 */
  [[nodiscard]] readiness prepare(const feature_input&) const noexcept;
  [[nodiscard]] bool build(const feature_input&, blackboard&, render_graph::builder&) const;
};
/** 阴影缓存准备的可选参数。 */
struct shadow_cache_options {
  gpu::upload_policy uploads{gpu::upload_policy::completed};
  /** 排队上传时第三代阴影图的总逻辑字节上限，零禁用。 */
  std::uint64_t extra_cache_bytes{16ull << 20};
};

/** 每个投影光源和视图独占一个缓存。设备线程串行调用。 */
class shadow_cache {
  friend class forward_view_state;
  friend class forward_renderer;
  material_result<bool> begin_impl(const gpu::device&, const shadow_plan&, gpu::shader_library,
                                   shadow_cache_options, detail::shadow_draw_source*);
  void watch(gpu::detail::notification&, bool) noexcept;
  struct state;
  std::unique_ptr<state> state_;
  material_result<bool> advance(const gpu::device&);
  // begin 成功后常量已固定，视图仍可能在创建。仅供 Forward 提前申请场景资源。
  shadow_maps pending_maps() const;
  opaque_request* pending_draw() noexcept;
  bool views_ready() const noexcept;

public:
  shadow_cache();
  ~shadow_cache();
  shadow_cache(shadow_cache&&) noexcept;
  shadow_cache& operator=(shadow_cache&&) noexcept;
  /** 复制所需数据，替换在途等待。返回 true 表示命中已完成的结果。 */
  [[nodiscard]] material_result<bool> begin(const gpu::device&, const shadow_plan&,
                                            gpu::shader_library, shadow_cache_options options = {});
  /** 空表示等待宿主推进。只准备绘制依赖，实际写入由主图执行。 */
  [[nodiscard]] std::optional<material_result<shadow_maps>> poll(const gpu::device&);
  /** 原地修改几何内容后须调用。不会撤销已提交的 GPU 工作。 */
  void invalidate() noexcept;
};
} // namespace granit::rendering
