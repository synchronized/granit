// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/pipeline.h>
namespace granit::rendering {
/** 使用标准片元布局和无资源的程序化顶点入口，名称只借用到 begin 返回。 */
struct opaque_item {
  material surface;
  gpu::shader_library library;
  std::string_view vertex;
  std::string_view entry = "main";
  std::uint32_t vertices = 3;
};
/** 有序不透明绘制，副本共享已准备的管线、材质及两个独立输出键。 */
class forward_opaque {
  friend class opaque_request;
  struct data;
  std::shared_ptr<const data> data_;
  explicit forward_opaque(std::shared_ptr<const data> data) : data_(std::move(data)) {}

public:
  [[nodiscard]] key<render_graph::version> color() const noexcept;
  [[nodiscard]] key<render_graph::version> depth() const noexcept;
  [[nodiscard]] readiness prepare(const feature_input&) const noexcept;
  [[nodiscard]] bool build(const feature_input&, blackboard&, render_graph::builder&) const;
};
/** 单设备线程串行推进。未完成时不发布部分管线。 */
class opaque_request {
  std::shared_ptr<forward_opaque::data> data_;
  std::vector<draw_pipeline_request> requests_;
  opaque_request() = default;

public:
  [[nodiscard]] static material_result<opaque_request>
  begin(const gpu::device&, std::span<const opaque_item>, gpu::texture_format);
  /** 空表示等待。终态后仅可销毁或重新赋值。 */
  [[nodiscard]] std::optional<material_result<forward_opaque>> try_take(const gpu::device&);
};
} // namespace granit::rendering
