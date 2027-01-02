// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <granit/rendering/draw.h>
#include <granit/rendering/pipeline.h>
#include <granit/standard/environment/environment.h>
#include <granit/standard/forward/layout.h>
#include <granit/standard/shadow/shadow.h>
namespace granit::rendering {
namespace detail {
struct forward_pool;
}
/** 仅检查几何布局，资源存活与设备归属仍须通过 geometry::valid_for 确认。 */
[[nodiscard]] forward_layout_issue
check_forward_layout(const geometry&, forward_inputs inputs = forward_inputs::basic) noexcept;
/** 使用标准片元布局和无资源的程序化顶点入口，名称只借用到 begin 返回。
 * 基础 begin 使用程序材质时只填写 surface 和所需顶点数，其他字段保留默认值。
 * 独立阶段和 begin_lit 仍须显式指定顶点库和名称。 */
struct opaque_item {
  material surface;
  gpu::shader_library library{};
  std::string_view vertex{};
  std::string_view entry = "main";
  std::uint32_t vertices = 3;
};
/** 有序不透明绘制，副本共享已准备的管线、材质及两个独立输出键。 */
class forward_opaque {
  friend struct forward_recipe;
  friend class opaque_request;
  friend class shadow_cache;
  friend class shadow_maps;
  [[nodiscard]] bool record(render_graph::builder&, render_graph::pass,
                            std::optional<render_graph::version>, render_graph::version) const;
  struct data;
  std::shared_ptr<const data> data_;
  bool capture_{};
  explicit forward_opaque(std::shared_ptr<const data> data) : data_(std::move(data)) {}

public:
  /** 组合相同设备和格式的天空背景。若启用 IBL，环境和参数必须相同。 */
  [[nodiscard]] material_result<forward_opaque> with_sky(const gpu::device&,
                                                         const forward_opaque&) const;
  [[nodiscard]] key<render_graph::version> color() const noexcept;
  [[nodiscard]] key<render_graph::version> depth() const noexcept;
  [[nodiscard]] readiness prepare(const feature_input&) const noexcept;
  [[nodiscard]] bool build(const feature_input&, blackboard&, render_graph::builder&) const;
};
/** 基础绘制的可选参数。 */
struct opaque_options {
  gpu::upload_policy uploads{gpu::upload_policy::completed};
};

/** 光照绘制的可选参数。 */
struct lit_options {
  std::string_view entry{"main"};
  gpu::upload_policy uploads{gpu::upload_policy::completed};
};

/** 场景绘制的可选参数。入口名称仅借用至创建函数返回，实例预算以字节计。 */
struct scene_options {
  std::string_view vertex{"mesh"};
  std::string_view fragment{"forward"};
  std::size_t instance_budget{SIZE_MAX};
  gpu::upload_policy uploads{gpu::upload_policy::completed};
};

/** 阴影接收场景的可选参数。 */
struct shadowed_scene_options {
  std::size_t instance_budget{SIZE_MAX};
  gpu::upload_policy uploads{gpu::upload_policy::completed};
};

/** 环境光场景的可选参数。shadows 指针仅借用至创建函数返回。 */
struct environment_scene_options {
  const shadow_maps* shadows{nullptr};
  std::uint32_t light_index{0};
  std::size_t instance_budget{SIZE_MAX};
  gpu::upload_policy uploads{gpu::upload_policy::completed};
};

/** 天空绘制的可选参数。 */
struct sky_options {
  gpu::upload_policy uploads{gpu::upload_policy::completed};
};

/** 单设备线程串行推进。未完成时不发布部分管线。 */
class opaque_request {
  gpu::upload_policy uploads_{gpu::upload_policy::completed};
  friend class forward_view_state;
  friend class forward_renderer;
  friend struct gpu::detail::compound_async;
  void watch(gpu::detail::notification&, bool) noexcept;
  std::optional<material_result<forward_opaque>> advance_async();
  std::shared_ptr<forward_opaque::data> data_;
  caors::vector<draw_pipeline_request> requests_;
  struct lighting_job;
  std::shared_ptr<lighting_job> lighting_;
  static material_result<opaque_request> initialize(const gpu::device&, gpu::texture_format,
                                                    gpu::upload_policy);
  void set_surface_exposure(float);
  material_result<bool> prepare_buffers();
  material_result<bool> prepare_upload(const gpu::device&, opaque_request* sky = nullptr,
                                       opaque_request* shadow = nullptr);
  material_result<bool> prepare_lighting(const gpu::device&);
  opaque_request() = default;
  friend class shadow_cache;
  static material_result<opaque_request> start(const gpu::device&, std::span<const opaque_item>,
                                               gpu::texture_format, const forward_lighting*,
                                               gpu::shader_library, std::string_view,
                                               std::string_view, const shadow_maps*, std::uint32_t,
                                               const environment_light*, gpu::upload_policy,
                                               detail::forward_pool* = nullptr);
  static material_result<opaque_request> sky_impl(const gpu::device&, gpu::texture_format,
                                                  const caors::math::mat4_t<float>&,
                                                  gpu::shader_library, const environment_light&,
                                                  sky_options, detail::forward_pool*);
  static material_result<opaque_request>
  scene_impl(const gpu::device&, const draw_list&, gpu::texture_format, const forward_lighting*,
             const caors::math::mat4_t<float>&, gpu::shader_library, std::string_view,
             std::string_view, std::size_t, const shadow_maps*, std::uint32_t,
             const environment_light*, gpu::upload_policy, std::span<const draw_batch> batches = {},
             detail::forward_pool* = nullptr, bool prepass = false);

public:
  [[nodiscard]] static material_result<opaque_request> begin(const gpu::device&,
                                                             std::span<const opaque_item>,
                                                             gpu::texture_format,
                                                             opaque_options options = {});
  /** 复用标准材质参数，使用指定片元入口和独立视图光照。复制所有借用至返回。 */
  [[nodiscard]] static material_result<opaque_request>
  begin_lit(const gpu::device&, std::span<const opaque_item>, gpu::texture_format,
            const forward_lighting&, gpu::shader_library, std::string_view fragment,
            lit_options options = {});
  /** 按连续兼容包分批。复制矩阵并保活几何和材质，预算只计算实例字节。 */
  [[nodiscard]] static material_result<opaque_request>
  begin_scene(const gpu::device&, const draw_list&, gpu::texture_format, const forward_lighting&,
              const caors::math::mat4_t<float>& view_projection, gpu::shader_library,
              scene_options options = {});
  /** 仅衰减指定光源，拒绝不匹配的投影或设备。请求保活贴图。 */
  [[nodiscard]] static material_result<opaque_request>
  begin_shadowed_scene(const gpu::device&, const draw_list&, gpu::texture_format,
                       const forward_lighting&, const caors::math::mat4_t<float>&,
                       gpu::shader_library, const shadow_maps&, std::uint32_t light_index,
                       shadowed_scene_options options = {});
  /** 使用同一线性环境照明各批次，可同时指定投影光源。 */
  [[nodiscard]] static material_result<opaque_request>
  begin_environment_scene(const gpu::device&, const draw_list&, gpu::texture_format,
                          const forward_lighting&, const caors::math::mat4_t<float>&,
                          gpu::shader_library, const environment_light&,
                          environment_scene_options options = {});
  /** 按零到一正向深度的视图投影矩阵还原天空方向，忽略相机平移。 */
  [[nodiscard]] static material_result<opaque_request>
  begin_sky(const gpu::device&, gpu::texture_format, const caors::math::mat4_t<float>&,
            gpu::shader_library, const environment_light&, sky_options options = {});
  /** 空表示等待。终态后仅可销毁或重新赋值。 */
  [[nodiscard]] std::optional<material_result<forward_opaque>> try_take(const gpu::device&);
};
} // namespace granit::rendering
