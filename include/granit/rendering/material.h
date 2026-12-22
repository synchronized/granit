// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/vector.h>
#include <caors/identity/guid.h>
#include <caors/math/types.h>
#include <granit/gpu/device.h>
#include <granit/gpu/shader_library.h>
#include <variant>

namespace granit::rendering {
namespace detail {
struct draw_access;
}
/** 矩阵按 Caors 的列索引访问，打包时按反射主序转换。向量容器表示定长矩阵数组。 */
using parameter_value =
    std::variant<float, caors::vec2, caors::vec3, caors::vec4, std::int32_t, std::uint32_t,
                 caors::mat3, caors::mat4, caors::vector<caors::mat3>, caors::vector<caors::mat4>>;
/** 由模板提供的族内稳定身份，禁止 nil。重命名和重新打包不改变身份。 */
using parameter_id = caors::guid;
/** 逻辑类型由默认值确定。名称与成员名只借用到创建返回。 */
struct parameter_desc {
  parameter_id id;
  std::string_view name, member;
  parameter_value initial;
};
/** 资源参数与数值参数共用族内 ID 和名称。每个目标绑定必须唯一并与类型匹配。 */
struct resource_parameter_desc {
  parameter_id id;
  std::string_view name;
  gpu::binding_kind kind;
  caors::vector<std::uint32_t> bindings;
  /** 同一逻辑资源的所有物理槽必须使用相同的采样接口。 */
  gpu::sampling_layout sampling{};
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

/** 以两个 caors::vec4 参数的第四分量分别提供透明度和裁剪阈值。 */
struct alpha_parameters {
  parameter_id opacity, cutoff;
};

/** 创建期间借用名称和声明，返回后可释放输入。binding 和 group 默认使用零号槽和组。 */
struct material_template_desc {
  std::string_view family;
  gpu::shader_library library{};
  std::string_view shader{}, entry{};
  std::uint32_t binding{};
  std::span<const parameter_desc> parameters;
  std::span<const resource_parameter_desc> resources{};
  std::optional<alpha_parameters> alpha{};
  std::uint32_t group{};
};

/** 主片元接口和可选附加 Program 的不可变参数模板，副本共享着色器库和布局。 */
class material_template {
  friend class draw_pipeline_request;
  friend struct detail::draw_access;

  struct data;
  std::shared_ptr<const data> data_;
  struct programs;
  std::shared_ptr<const programs> programs_;
  explicit material_template(std::shared_ptr<const data> data) : data_(std::move(data)) {}
  friend class material_instance;
  friend class material;
  friend class prepared_material;
  static material_result<material_template> create_impl(gpu::shader_program,
                                                        material_template_desc);

public:
  /** 持有当前目标的完整图形程序。描述中的 library、shader、entry 须留空。 */
  [[nodiscard]] static material_result<material_template> create(gpu::shader_program program,
                                                                 material_template_desc desc);
  /** 深复制声明，仅映射指定组的一个 Uniform 块和采样资源。其余组由绘制方提供。 */
  [[nodiscard]] static material_result<material_template> create(material_template_desc desc);
  /** 按主模板的逻辑名称精确查询数值或资源 ID。未找到返回 invalid_parameter。 */
  [[nodiscard]] material_result<parameter_id> find_parameter(std::string_view name) const;
  /** 返回追加指定用途的新模板。布局须为同族单入口，按 ID 读取主模板的参数子集。
   * 默认值和覆盖模式由主模板决定。用途非空、区分大小写且唯一。 */
  [[nodiscard]] material_result<material_template>
  with_program(std::string_view usage, const material_template& layout) const;
  /** 当前片元入口的材质组号。 */
  [[nodiscard]] std::uint32_t group_index() const noexcept;
  [[nodiscard]] std::string_view family() const noexcept;
  /** 借用至最后一份模板释放。 */
  [[nodiscard]] std::span<const parameter_desc> parameters() const noexcept;
  /** 资源声明及物理目标借用至最后一份模板释放。 */
  [[nodiscard]] std::span<const resource_parameter_desc> resource_parameters() const noexcept;
};
enum class migration_policy { preserve_all, drop_incompatible };
struct migration_report {
  bool applied{};
  caors::vector<parameter_id> retained, removed, incompatible;
};
/** edit 同步捕获资源。直接传给 prepare 时由调用方保活至发布。 */
struct material_resources {
  parameter_id id;
  std::variant<gpu::texture_view_ref, gpu::sampler_ref> resource;
};
/** 批量编辑中的数值参数，空值恢复模板默认值。 */
struct parameter_edit {
  parameter_id id;
  std::optional<parameter_value> value;
};
/** 网格的覆盖方式。混合材质参与透明排序，不投射阴影。 */
enum class alpha_mode { opaque, mask, blend };
/** 已发布快照，持有原定义、布局和绑定，公开引用随快照或设备失效。 */
class material {
  friend struct detail::draw_access;
  gpu::buffer_ref parameters() const noexcept;
  struct data;
  std::shared_ptr<const data> data_;
  friend class material_instance;
  explicit material(std::shared_ptr<const data> data) : data_(std::move(data)) {}

public:
  /** 获取同一次发布的附加用途快照。未知用途返回 invalid_definition。 */
  [[nodiscard]] material_result<material> program(std::string_view usage) const;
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
  caors::vector<std::optional<parameter_value>> overrides_;
  std::uint64_t revision_{1};
  alpha_mode alpha_{};
  std::shared_ptr<const int> pending_;
  std::optional<material> current_;
  struct selection;
  std::unique_ptr<selection> selected_;
  material_result<bool> validate_edits(std::span<const parameter_edit>) const;
  material_result<void> publish_impl(const gpu::device&, prepared_material&, bool advance);
  void commit_edits(std::span<const parameter_edit>);
  material_result<caors::shared_byte_buffer> pack_layout(const material_template&) const;

public:
  explicit material_instance(material_template);
  material_instance(material_instance&&) noexcept;
  material_instance& operator=(material_instance&&) noexcept;
  ~material_instance();
  [[nodiscard]] std::uint64_t revision() const noexcept { return revision_; }
  /** 仅适用于声明了透明度参数的模板。成功修改撤回未发布的准备请求。 */
  [[nodiscard]] material_result<void> set_alpha_mode(alpha_mode);
  /** 未知、类型不符或非有限值不改变修订。 */
  [[nodiscard]] material_result<void> set(parameter_id, parameter_value);
  /** 查询数值覆盖或持续资源选择。显式写入默认值也算覆盖。未知参数返回 invalid_parameter。 */
  [[nodiscard]] material_result<bool> has_override(parameter_id) const;
  /** 恢复模板默认值。实际清除时才递增修订并撤回未发布候选，已发布快照不变。 */
  [[nodiscard]] material_result<void> clear_override(parameter_id);
  [[nodiscard]] material_result<parameter_value> get(parameter_id) const;
  /** 在实例控制线程批量设置或清除数值覆盖，无需设备。输入只借用至返回。
   * 重复 ID 或非法数值使整批失败。失败及无变化保留修订和待发布候选。
   * 首次显式写入默认值也建立覆盖。有变化时整批只升一次修订。 */
  [[nodiscard]] material_result<void> edit(std::span<const parameter_edit> parameters);
  /** 在设备线程一次提交资源和数值修改。每个参数 ID 只能出现一次，失败无副作用。
   * 重传相同的有效引用且数值覆盖不变时保留修订及候选。失效引用仍会被拒绝。
   * 资源按参数 ID 增量选择，成功后可释放原所有者。clears 指定要撤销的资源选择，
   * 不得重复或与设置项重叠。首次重绑须在同一批设置或清除所有待恢复项。 */
  [[nodiscard]] material_result<void> edit(const gpu::device&,
                                           std::span<const material_resources> resources,
                                           std::span<const parameter_edit> parameters = {},
                                           std::span<const parameter_id> clears = {});
  /** 设备丢失或切换时在控制线程调用，撤销候选并释放当前快照及设备引用。
   * 保留逻辑修订和资源参数 ID。已发出的快照与命令独立保活。 */
  void detach_device() noexcept;
  /** 取得待重绑的持续选择。由宿主解析资源后用 edit 重新关联或清除。 */
  [[nodiscard]] caors::vector<parameter_id> pending_resources() const;
  /** 清除指定资源选择。清除最后一项后可换设备，原设备关闭后仍可清除。 */
  [[nodiscard]] material_result<void> clear_resource(parameter_id id);
  /** 返回独立的只读 Uniform 字节快照。 */
  [[nodiscard]] material_result<caors::shared_byte_buffer> pack() const;
  /** 按附加用途的布局打包同一份数值。未知用途返回 invalid_definition。 */
  [[nodiscard]] material_result<caors::shared_byte_buffer> pack(std::string_view usage) const;
  /** 按同族稳定 ID 重映射显式覆盖，不自动发布。 */
  [[nodiscard]] material_result<migration_report>
  migrate(material_template next, migration_policy policy = migration_policy::preserve_all);
  /** 沿用持续选择，临时输入仅补足未选资源参数。全部用途一起准备和发布。 */
  [[nodiscard]] material_result<prepared_material>
  prepare(const gpu::device&, std::span<const material_resources> resources = {});
  /** 设备线程非阻塞推进最新候选，可能提交上传。空表示等待，成功即发布并返回快照。
   * 错实例返回 stale，不消费原实例的候选。推进失败（含错设备）终止候选，保留旧快照。
   * 临时资源仍须保活至发布。成功后重复调用返回 stale。 */
  [[nodiscard]] std::optional<material_result<material>> try_publish(const gpu::device&,
                                                                     prepared_material&);
  /** 只允许发布最新就绪候选。失败保留原快照。 */
  [[nodiscard]] material_result<void> publish(const gpu::device&, prepared_material&&);
  /** 返回适用于该设备的最后成功快照，可能早于当前 CPU 修订。 */
  [[nodiscard]] material_result<material> current(const gpu::device&) const;
};
/** 使用设备管线服务解析三角列表。宿主线程调用，释放请求即取消观察。 */
class draw_pipeline_request {
  friend struct detail::draw_access;
  struct state;
  std::unique_ptr<state> state_;
  explicit draw_pipeline_request(std::unique_ptr<state>);

public:
  draw_pipeline_request(draw_pipeline_request&&) noexcept;
  draw_pipeline_request& operator=(draw_pipeline_request&&) noexcept;
  ~draw_pipeline_request();
  /** 直接使用材质模板保留的顶点与片元组合。独立阶段模板返回 incompatible。 */
  [[nodiscard]] static material_result<draw_pipeline_request>
  begin(const gpu::device&, material, gpu::texture_format, gpu::depth_state depth = {},
        std::span<const gpu::bind_group_layout_ref> groups = {}, gpu::vertex_layout vertices = {},
        gpu::graphics_specialization specialization = {});
  /** 仅用于独立阶段模板，不能覆盖已绑定程序的顶点。复制所需制品、布局和绑定快照，拒绝跨设备。
   * groups 按组号提供完整布局，材质槽传入该快照的 layout()。省略时仅使用第零组材质。
   * 顶点布局、组数组和阶段特化值借用到返回。两阶段静态绑定冲突或超出设备额度时，
   * 在请求模块前返回 incompatible。最终布局和管线结果由 try_take 交付。
   * 纯深度使用 texture_format::none，须启用深度比较并提供无颜色输出的片元入口。 */
  [[nodiscard]] static material_result<draw_pipeline_request>
  begin(const gpu::device&, material, gpu::shader_library, std::string_view vertex,
        std::string_view entry, gpu::texture_format, gpu::depth_state depth = {},
        std::span<const gpu::bind_group_layout_ref> groups = {}, gpu::vertex_layout vertices = {},
        gpu::graphics_specialization specialization = {});
  /** 单次取值，空表示等待实例推进。 */
  [[nodiscard]] std::optional<material_result<gpu::graphics_pipeline>> try_take(const gpu::device&);
};
} // namespace granit::rendering
