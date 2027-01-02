// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/standard/forward/opaque.h>
#include <granit/standard/post/post.h>
#include <span>

namespace granit::rendering {
/** 本次准备的路径选择。disabled 表示未请求，其余非 enabled 值给出首个未启用原因。 */
enum class forward_path {
  disabled,
  enabled,
  empty_scene,
  non_opaque,
  blended,
  ambient_cube,
  uniform_environment,
  linear_atlas_unavailable,
  binding_limit,
  depth_shadows_unavailable,
  missing_program,
  unsupported_output,
  single_batch,
  already_ordered
};
struct forward_paths {
  forward_path cube_ibl{}, depth_prepass{}, depth_sort{}, direct_surface{}, depth_shadows{};
};

/** 标准 Forward 组合及其输出键。宿主追加输出特性后按视图实例化。 */
struct forward_recipe {
  pipeline_definition definition;
  /** 已准备配方的实际选择，按值返回，不依赖视图状态的后续复用。 */
  [[nodiscard]] forward_paths paths() const noexcept { return paths_; }
  /** 已配置终端窗口时不得再次追加输出。直出时不提供中间颜色键。 */
  [[nodiscard]] bool direct_surface() const noexcept { return direct_.has_value(); }
  /** 仅直出配方可用。以相同绘制和窗口格式重放到离屏附件并回读，不访问交换链。 */
  [[nodiscard]] material_result<pipeline_definition> direct_readback() const;
  key<render_graph::version> hdr, depth, color;

  /** 由 encode_srgb 直接输出到同尺寸窗口。支持时合并 RGBA8 色调映射与编码，
   * 有附加滤镜或旧归档时沿用 color。需要读回中间颜色时请使用 encode.to_surface(color)。 */
  [[nodiscard]] material_result<surface_pass> to_surface(const post_filter& encode) const;

  /** 设备线程组合已准备的 RGBA16F 场景和色调映射，自动登记场景使用的阴影。
   * filters 只在调用期间借用，按顺序处理线性颜色，sRGB 编码只能放在末尾。
   */
  [[nodiscard]] static material_result<forward_recipe>
  compose(const forward_opaque& scene, const post_filter& tone, manual_exposure exposure,
          std::span<const post_filter> filters = {});

private:
  friend class forward_view_state;
  static forward_recipe present(const forward_opaque&);
  forward_paths paths_{};
  std::optional<forward_opaque> direct_;
  std::optional<post_pass> mapping_;
};

/** 单方向光、环境与天空。scene_view 仅借用到 begin 返回，矩阵使用零到一深度。 */
struct forward_input {
  const view& scene_view;
  directional_light sun{};
  shadow_settings shadows{};
  manual_exposure exposure{};
  /** 统一控制场景、天空与各阴影层。提前消费时在帧退休检查绘制点连续成功。 */
  gpu::upload_policy uploads{gpu::upload_policy::completed};
  /** 本视图第三代存储的逻辑字节上限。优先容纳全部阴影层，余量均分给缓冲。 */
  std::uint64_t extra_cache_bytes{16ull << 20};
  /** 设置同尺寸终端窗口的 encode_srgb 滤镜。自动追加输出，允许跳过 HDR 中间颜色。
   * 需要后处理、缩放、叠加或读回时留空，照常使用配方输出键。 */
  std::optional<post_filter> window{};
};

class forward_renderer;
/** 每视图独占的准备状态与阴影缓存。仅设备线程使用，移动转移等待及缓存。 */
class forward_view_state {
  friend class forward_renderer;
  struct state;
  std::unique_ptr<state> data_;
  static std::optional<material_result<forward_recipe>> advance(state&, const gpu::device&);
  static void watch(state&, gpu::detail::notification&, bool) noexcept;

public:
  /** 独占一次准备的等待权。销毁或取消后可重新等待或轮询。 */
  class request {
    friend class forward_view_state;
    friend struct gpu::detail::compound_async;
    struct slot;
    std::unique_ptr<slot> slot_;
    explicit request(state*);
    void watch(gpu::detail::notification&, bool) noexcept;
    std::optional<material_result<forward_recipe>> advance_async();

  public:
    request(request&&) noexcept;
    request& operator=(request&&) noexcept;
    ~request();
  };
  /** 在设备线程取得当前等待权。等待结果在空闲时为 stale，重复等待为 not_ready。 */
  [[nodiscard]] request wait() &;
  forward_view_state();
  ~forward_view_state();
  forward_view_state(forward_view_state&&) noexcept;
  forward_view_state& operator=(forward_view_state&&) noexcept;
  /** 空值表示仍需宿主推进。终态仅交付一次，空闲时返回 stale。错设备不消费请求。 */
  [[nodiscard]] std::optional<material_result<forward_recipe>> try_take(const gpu::device&);
  /** 放弃准备并释放视图缓存。换设备、换渲染器或原地修改几何内容前调用。 */
  void invalidate() noexcept;
};

/** 主视图优化。可能改变等深片元覆盖顺序，默认均关闭。 */
struct forward_options {
  /** 有限非负的视深分段宽度（世界单位），零保持原序。 */
  float opaque_depth_step{};
  /** 仅纯不透明场景复用相同顶点着色器预写深度。 */
  bool depth_prepass{};
};

/** 可复制的共享配置。无视图注册表，释放后未完成的视图仍持有配置。 */
class forward_renderer {
  friend class forward_view_state;
  struct config;
  std::shared_ptr<const config> data_;
  explicit forward_renderer(std::shared_ptr<const config> data) : data_(std::move(data)) {}

public:
  /** 在设备线程共享已就绪的色调映射与环境资源。跨设备或错误滤镜失败。 */
  [[nodiscard]] static material_result<forward_renderer> create(const gpu::device&,
                                                                gpu::shader_library,
                                                                post_filter tone, environment_light,
                                                                forward_options = {});
  /** 启动视图准备。重复开始返回 not_ready。准备可上传数据，场景提交及呈现由宿主负责。 */
  [[nodiscard]] material_result<void> begin(const gpu::device&, forward_view_state&,
                                            const forward_input&) const;
};
} // namespace granit::rendering
