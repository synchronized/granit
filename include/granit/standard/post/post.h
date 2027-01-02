// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/rendering/material.h>
#include <granit/rendering/pipeline.h>
namespace granit::rendering {
/** 按视图独立设置。相机 EV100 增加一档使亮度减半，正补偿一档使亮度翻倍。 */
struct manual_exposure {
  float ev100{}, compensation_ev{};
  /** 非有限输入或无法表示的正倍率返回 invalid_argument。 */
  [[nodiscard]] caors::result<float> linear_scale() const noexcept;
};
enum class surface_filter { nearest, bilinear };
enum class post_effect { tone_map, fxaa, encode_srgb };
class post_pass;
class post_request;
class surface_pass;
/** 同设备各视图共享已就绪的管线，不保存可变曝光状态。 */
class post_filter {
  friend struct forward_recipe;
  friend class forward_renderer;
  bool window_for(const gpu::device&) const noexcept;
  gpu::texture_format direct_format(const post_filter&) const noexcept;
  bool tone_for(const gpu::device&) const noexcept;
  [[nodiscard]] bool encodes_srgb() const noexcept;
  friend class post_pass;
  friend class surface_pass;
  friend class post_request;
  struct data;
  std::shared_ptr<const data> data_;
  explicit post_filter(std::shared_ptr<const data> d) : data_(std::move(d)) {}

public:
  /** 按值冻结输入键与曝光。仅 tone_map 需要曝光，缺少或多传均失败。 */
  [[nodiscard]] material_result<post_pass>
  apply(key<render_graph::version>, std::optional<manual_exposure> exposure = {}) const;
  /** 仅供 encode_srgb 使用。指定窗口像素大小时默认最近邻缩放，双线性在编码前过滤。
   * 零尺寸返回 invalid_parameter，不支持缩放的旧归档返回 incompatible。 */
  [[nodiscard]] material_result<surface_pass>
  to_surface(key<render_graph::version> input, std::optional<gpu::pixel_extent> output = {},
             surface_filter filter = surface_filter::nearest) const;
};
/** 只声明输出，提交与呈现由宿主驱动。 */
class surface_pass {
  friend struct forward_recipe;
  float exposure_{};
  surface_filter filter_{};
  friend class post_filter;
  post_filter mapper_;
  key<render_graph::version> input_;
  std::optional<gpu::pixel_extent> output_;
  surface_pass(post_filter mapper, key<render_graph::version> input,
               std::optional<gpu::pixel_extent> output)
      : mapper_(std::move(mapper)), input_(std::move(input)), output_(output) {}

public:
  [[nodiscard]] readiness prepare(const feature_input&) const noexcept;
  [[nodiscard]] bool build(const feature_input&, blackboard&, render_graph::builder&) const;
};
/** 独立全屏特性。输入须为线性预乘颜色。通过输出键连接后续特性。 */
class post_pass {
  friend struct forward_recipe;
  friend class post_filter;
  post_filter mapper_;
  key<render_graph::version> input_, output_;
  float scale_;
  post_pass(post_filter mapper, key<render_graph::version> input, float scale)
      : mapper_(std::move(mapper)), input_(std::move(input)), scale_(scale) {}

public:
  [[nodiscard]] key<render_graph::version> color() const noexcept { return output_; }
  [[nodiscard]] readiness prepare(const feature_input&) const noexcept;
  [[nodiscard]] bool build(const feature_input&, blackboard&, render_graph::builder&) const;
};
/** 设备线程发起并轮询。销毁请求放弃结果。 */
class post_request {
  std::optional<caors::result<post_filter, material_issue>> advance_async();
  friend struct gpu::detail::compound_async;
  void watch(gpu::detail::notification*) noexcept;
  struct state;
  std::unique_ptr<state> state_;
  explicit post_request(std::unique_ptr<state>);

public:
  post_request(post_request&&) noexcept;
  post_request& operator=(post_request&&) noexcept;
  ~post_request();
  /** 保活 fullscreen 和指定效果的制品快照。输出格式独立于 HDR 帧格式。 */
  [[nodiscard]] static material_result<post_request> begin(const gpu::device&, gpu::shader_library,
                                                           post_effect, gpu::texture_format);
  /** 空表示等待，消费终态后再次调用返回 stale。 */
  [[nodiscard]] std::optional<material_result<post_filter>> try_take(const gpu::device&);
};
} // namespace granit::rendering
