// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/draw.h>
#include <granit/rendering/pipeline.h>
#include <granit/rendering/shadow.h>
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
  friend class shadow_cache;
  friend class shadow_maps;
  [[nodiscard]] bool record(render_graph::builder&, render_graph::pass, render_graph::version,
                            render_graph::version) const;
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
  struct lighting_job;
  std::shared_ptr<lighting_job> lighting_;
  material_result<bool> prepare_lighting(const gpu::device&);
  opaque_request() = default;
  friend class shadow_cache;
  static material_result<opaque_request> start(const gpu::device&, std::span<const opaque_item>,
                                               gpu::texture_format, const forward_lighting*,
                                               gpu::shader_library, std::string_view,
                                               std::string_view, const shadow_maps*, std::uint32_t);
  static material_result<opaque_request>
  scene_impl(const gpu::device&, const draw_list&, gpu::texture_format, const forward_lighting*,
             const caors::math::mat4_t<float>&, gpu::shader_library, std::string_view,
             std::string_view, std::size_t, const shadow_maps*, std::uint32_t);

public:
  [[nodiscard]] static material_result<opaque_request>
  begin(const gpu::device&, std::span<const opaque_item>, gpu::texture_format);
  /** 复用标准材质参数，使用指定片元入口和独立视图光照。复制所有借用至返回。 */
  [[nodiscard]] static material_result<opaque_request>
  begin_lit(const gpu::device&, std::span<const opaque_item>, gpu::texture_format,
            const forward_lighting&, gpu::shader_library, std::string_view fragment,
            std::string_view entry = "main");
  /** 按连续兼容包分批。复制矩阵并保活几何和材质，预算只计算实例字节。 */
  [[nodiscard]] static material_result<opaque_request>
  begin_scene(const gpu::device&, const draw_list&, gpu::texture_format, const forward_lighting&,
              const caors::math::mat4_t<float>& view_projection, gpu::shader_library,
              std::string_view vertex = "mesh", std::string_view fragment = "forward",
              std::size_t instance_budget = SIZE_MAX);
  /** 仅衰减指定光源，拒绝不匹配的投影或设备。请求保活贴图。 */
  [[nodiscard]] static material_result<opaque_request>
  begin_shadowed_scene(const gpu::device&, const draw_list&, gpu::texture_format,
                       const forward_lighting&, const caors::math::mat4_t<float>&,
                       gpu::shader_library, const shadow_maps&, std::uint32_t light_index,
                       std::size_t instance_budget = SIZE_MAX);
  /** 空表示等待。终态后仅可销毁或重新赋值。 */
  [[nodiscard]] std::optional<material_result<forward_opaque>> try_take(const gpu::device&);
};
} // namespace granit::rendering
