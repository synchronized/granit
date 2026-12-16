// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <array>
#include <granit/gpu/shader_library.h>
#include <variant>
#include <vector>

namespace granit::rendering {
using float2 = std::array<float, 2>;
using float3 = std::array<float, 3>;
using float4 = std::array<float, 4>;
using parameter_value = std::variant<float, float2, float3, float4, std::int32_t, std::uint32_t>;
using parameter_id = std::uint64_t;
/** 逻辑类型由默认值确定。名称与成员名只借用到创建返回。 */
struct parameter_desc {
  parameter_id id;
  std::string_view name, member;
  parameter_value initial;
};
enum class material_issue {
  invalid_definition,
  invalid_parameter,
  incompatible,
  invalid_resource,
  stale,
  not_ready,
  allocation_failed,
  upload_failed,
  device_mismatch
};
template <class T> using material_result = caors::result<T, material_issue>;

/** 单个片元接口的不可变参数模板，副本共享着色器库和布局。 */
class material_template {
  friend class draw_pipeline_request;
  friend struct standard_surface;
  struct data;
  std::shared_ptr<const data> data_;
  explicit material_template(std::shared_ptr<const data> data) : data_(std::move(data)) {}
  friend class material_instance;
  friend class material;
  friend class prepared_material;

public:
  /** 深复制声明并检查目标入口、Uniform 绑定和反射布局，无需设备。 */
  [[nodiscard]] static material_result<material_template>
  create(std::string_view family, gpu::shader_library library, std::string_view shader,
         std::string_view entry, std::uint32_t binding, std::span<const parameter_desc> parameters);
  [[nodiscard]] std::string_view family() const noexcept;
  /** 借用至最后一份模板释放。 */
  [[nodiscard]] std::span<const parameter_desc> parameters() const noexcept;
};
/** 标准颜色材质。逻辑 ID 与 HLSL 成员偏移独立，供标准或用户片元入口使用。 */
struct standard_surface {
  static constexpr parameter_id base_color = 1, emission_metallic = 2, surface_factors = 3;
  [[nodiscard]] static bool matches(const material_template&) noexcept;
  /** 校验目标对应的完整入口反射。失败不发起设备请求。 */
  [[nodiscard]] static material_result<material_template>
  create(gpu::shader_library library, std::string_view shader, std::string_view entry = "main");
};
enum class migration_policy { preserve_all, drop_incompatible };
struct migration_report {
  bool applied{};
  std::vector<parameter_id> retained, removed, incompatible;
};
/** 只借用实际资源至发布。改选资源时调用方重新发起准备。 */
struct material_resources {
  std::uint32_t binding;
  std::variant<gpu::texture_view_ref, gpu::sampler_ref> resource;
};
/** 标准网格的覆盖方式。混合材质参与透明排序，不投射阴影。 */
enum class alpha_mode { opaque, mask, blend };
/** 已发布快照，持有原定义、布局和绑定，公开引用随快照或设备失效。 */
class material {
  friend class opaque_request;
  gpu::buffer_ref parameters() const noexcept;
  struct data;
  std::shared_ptr<const data> data_;
  friend class material_instance;
  explicit material(std::shared_ptr<const data> data) : data_(std::move(data)) {}

public:
  [[nodiscard]] alpha_mode alpha() const noexcept;
  /** 仅常量裁剪材质可能完全不可见。 */
  [[nodiscard]] bool discarded() const noexcept;
  [[nodiscard]] gpu::bind_group_ref group() const noexcept;
  [[nodiscard]] gpu::bind_group_layout_ref layout() const noexcept;
  [[nodiscard]] std::uint64_t revision() const noexcept;
  [[nodiscard]] material_template definition() const noexcept;
};
/** 宿主线程持有候选，释放即放弃发布，已提交上传仍需推进。 */
class prepared_material {
  struct state;
  std::unique_ptr<state> state_;
  explicit prepared_material(std::unique_ptr<state>);
  friend class material_instance;

public:
  prepared_material(prepared_material&&) noexcept;
  prepared_material& operator=(prepared_material&&) noexcept;
  ~prepared_material();
  /** 非阻塞，返回 false 时等待宿主继续推进实例。失败为终态。 */
  [[nodiscard]] material_result<bool> poll(const gpu::device&);
};
/** 单控制线程编辑的参数实例。GPU 操作须在设备线程串行调用。 */
class material_instance {
  material_template definition_;
  std::vector<std::optional<parameter_value>> overrides_;
  std::uint64_t revision_{1};
  alpha_mode alpha_{};
  std::shared_ptr<const int> pending_;
  std::optional<material> current_;

public:
  explicit material_instance(material_template);
  material_instance(material_instance&&) noexcept = default;
  material_instance& operator=(material_instance&&) noexcept = default;
  [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
  /** 仅适用于标准材质。成功修改撤回未发布的准备请求。 */
  [[nodiscard]] material_result<void> set_alpha_mode(alpha_mode);
  /** 未知、类型不符或非有限值不改变修订。 */
  [[nodiscard]] material_result<void> set(parameter_id, parameter_value);
  [[nodiscard]] material_result<parameter_value> get(parameter_id) const;
  /** 返回独立的只读 Uniform 字节快照。 */
  [[nodiscard]] material_result<caors::shared_byte_buffer> pack() const;
  /** 按同族稳定 ID 重映射显式覆盖，不自动发布。 */
  [[nodiscard]] material_result<migration_report>
  migrate(material_template next, migration_policy policy = migration_policy::preserve_all);
  /** 新准备取代之前未发布的候选。输入标识按值复制。 */
  [[nodiscard]] material_result<prepared_material>
  prepare(const gpu::device&, std::span<const material_resources> resources = {});
  /** 只允许发布最新就绪候选。失败保留原快照。 */
  [[nodiscard]] material_result<void> publish(const gpu::device&, prepared_material&&);
  /** 返回适用于该设备的最后成功快照，可能早于当前 CPU 修订。 */
  [[nodiscard]] material_result<material> current(const gpu::device&) const;
};
/** 使用设备管线服务解析无顶点流的三角列表。宿主线程调用，释放请求即取消观察。 */
class draw_pipeline_request {
  friend class canvas_request;
  friend class debug_request;
  friend class pick_request;
  friend class post_request;
  friend class opaque_request;
  static material_result<draw_pipeline_request>
  prepare(const gpu::device&, std::optional<material>, const gpu::shader_library&,
          std::string_view vertex, std::string_view entry, gpu::texture_format, gpu::depth_state,
          gpu::bind_group_layout_ref, const gpu::shader_artifact&, const gpu::reflected_entry&,
          gpu::vertex_layout = {}, gpu::blend_mode = {});
  struct state;
  std::unique_ptr<state> state_;
  explicit draw_pipeline_request(std::unique_ptr<state>);

public:
  draw_pipeline_request(draw_pipeline_request&&) noexcept;
  draw_pipeline_request& operator=(draw_pipeline_request&&) noexcept;
  ~draw_pipeline_request();
  /** 复制所需制品和绑定快照，拒绝跨设备和有资源绑定的顶点入口。 */
  [[nodiscard]] static material_result<draw_pipeline_request>
  begin(const gpu::device&, material, gpu::shader_library, std::string_view vertex,
        std::string_view entry, gpu::texture_format, gpu::depth_state depth = {});
  /** 单次取值，空表示等待实例推进。 */
  [[nodiscard]] std::optional<material_result<gpu::graphics_pipeline>> try_take(const gpu::device&);
};
} // namespace granit::rendering
