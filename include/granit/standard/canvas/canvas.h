// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <granit/rendering/material.h>
#include <granit/rendering/pipeline.h>
#include <memory>
#include <optional>
#include <span>

namespace granit::rendering {
/** 左上为原点，Y 向下。逻辑视口映射到整个物理目标。 */
struct canvas_viewport {
  caors::vec2 origin{}, extent{};
};
struct canvas_rect {
  float x{}, y{}, width{}, height{};
  friend bool operator==(canvas_rect, canvas_rect) = default;
};
struct canvas_vertex {
  caors::vec2 position{}, uv{};
  caors::vec4 color{1, 1, 1, 1};
};
/** 可选图外直通纹理。视图和采样器成对借用至请求就绪。空裁剪不产生绘制。 */
struct canvas_state {
  gpu::texture_view_ref image{};
  gpu::sampler_ref sampler{};
  std::optional<canvas_rect> clip{};
  friend bool operator==(const canvas_state&, const canvas_state&) = default;
};
/** 宿主侧有序列表，修改须外部同步。颜色为线性直通 RGBA。 */
class canvas_list {
  friend class text_atlas;
  friend class canvas_request;
  struct batch {
    canvas_state state;
    std::uint32_t first, count;
  };
  caors::vector<canvas_vertex> vertices_;
  caors::vector<std::uint32_t> indices_;
  caors::vector<batch> batches_;

public:
  /** 复制三角列表并重定位局部索引。参数无效时原列表不变。 */
  [[nodiscard]] material_result<void> append(std::span<const canvas_vertex>,
                                             std::span<const std::uint32_t>, canvas_state = {});
  /** 用完整 UV 范围填充矩形。宽高须为正。 */
  [[nodiscard]] material_result<void> fill_rect(canvas_rect, caors::vec4, canvas_state = {});
  [[nodiscard]] std::size_t batch_count() const noexcept { return batches_.size(); }
  void clear() noexcept;
};
class canvas_request;
/** 共享已上传的几何与绑定。独立绘制清为透明黑，叠加要求输入尺寸及格式匹配。 */
class canvas_layer {
  friend class canvas_request;
  struct data;
  std::shared_ptr<const data> data_;
  key<render_graph::version> output_;
  std::optional<key<render_graph::version>> input_;
  explicit canvas_layer(std::shared_ptr<const data> data) : data_(std::move(data)) {}

public:
  /** 派生独立输出键，可复用同一份冻结的绘制数据。 */
  [[nodiscard]] canvas_layer over(key<render_graph::version>) const;
  [[nodiscard]] key<render_graph::version> color() const noexcept { return output_; }
  [[nodiscard]] readiness prepare(const feature_input&) const noexcept;
  [[nodiscard]] bool build(const feature_input&, blackboard&, render_graph::builder&) const;
};
/** 设备线程串行复用。副本共享最近三份几何和单图集绑定，清空不影响在途请求。 */
class canvas_cache {
  friend class canvas_request;
  struct data;
  std::shared_ptr<data> data_;
};
/** 设备线程异步请求。销毁可放弃结果，不撤销已接纳的上传。 */
class canvas_request {
  gpu::upload_policy uploads_{gpu::upload_policy::completed};
  struct state;
  std::unique_ptr<state> state_;
  explicit canvas_request(std::unique_ptr<state>);

public:
  /** 在首次推进前选择内部上传交付时机。提前消费仅限默认队列，见 gpu::queued。 */
  void set_upload_policy(gpu::upload_policy policy) noexcept { uploads_ = policy; }
  canvas_request(canvas_request&&) noexcept;
  canvas_request& operator=(canvas_request&&) noexcept;
  ~canvas_request();
  /** 返回前复制列表和视口，保活着色器库。预算只计算顶点和索引字节。 */
  [[nodiscard]] static material_result<canvas_request>
  begin(const gpu::device&, gpu::shader_library, gpu::texture_format, canvas_viewport,
        const canvas_list&, std::size_t budget = SIZE_MAX, canvas_cache* cache = nullptr);
  /** 空表示等待，终态只能消费一次。 */
  [[nodiscard]] std::optional<material_result<canvas_layer>> try_take(const gpu::device&);
};
} // namespace granit::rendering
