// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/base/result.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <caors/identity/guid.h>
#include <caors/math/types.h>
#include <granit/gpu/shader/format.h>
#include <granit/gpu/shader/reflection.h>
#include <memory>
#include <variant>

namespace granit::rendering {
/** 网格的覆盖方式。混合材质参与透明排序，不投射阴影。 */
enum class alpha_mode { opaque, mask, blend };
/** 标准场景以逆时针为正面。默认不剔除也不翻法线，显式双面在背面翻转着色法线。 */
enum class surface_sidedness { unchanged, single_sided, double_sided };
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
  missing_type,
  device_mismatch
};
template <class T> using material_result = caors::result<T, material_issue>;

/** 以两个 caors::vec4 参数的第四分量分别提供透明度和裁剪阈值。 */
struct alpha_parameters {
  parameter_id opacity, cutoff;
  /** 覆盖率依赖片元采样，不能按常量提前丢弃整个绘制包。 */
  bool sampled{};
};

/** 批量编辑中的数值参数，空值恢复模板默认值。 */
struct parameter_edit {
  parameter_id id;
  std::optional<parameter_value> value;
};
/** 每个目标显式选择成员和绑定。所有输入只借用至解析返回。 */
struct material_layout_desc {
  std::string_view family;
  std::span<const parameter_desc> parameters;
  std::span<const resource_parameter_desc> resources{};
  std::optional<alpha_parameters> alpha{};
  std::uint32_t group{}, binding{};
};
struct layout_error {
  material_issue issue;
  gpu::shader_format target;
  std::uint32_t group{}, binding{};
  parameter_id id{};
  caors::string field{};
};
/** 比较同族模板的显式覆盖值、打包结果及材质组接口，不保证设备资源仍有效。 */
struct layout_compatibility {
  bool values{}, bytes{}, bindings{};
};
namespace detail {
struct layout_data;
}
/** 不可变的 CPU 快照，副本共享存储。返回的视图借用至最后一份副本释放。 */
class material_layout {
  std::shared_ptr<const detail::layout_data> data_;
  explicit material_layout(std::shared_ptr<const detail::layout_data> data)
      : data_(std::move(data)) {}
  friend class material_template;

public:
  /** 严格检查字段类型。旧反射缺少类型时返回 missing_type，需重建对应阶段。 */
  [[nodiscard]] static caors::result<material_layout, layout_error>
  resolve(gpu::shader_format target, const gpu::reflected_entry& entry, material_layout_desc desc);
  [[nodiscard]] gpu::shader_format target() const noexcept;
  [[nodiscard]] std::uint32_t group_index() const noexcept;
  [[nodiscard]] std::uint32_t uniform_binding() const noexcept;
  [[nodiscard]] std::size_t byte_size() const noexcept;
  /** 按 GUID 查找物理字段或采样槽，未找到返回空指针。 */
  [[nodiscard]] const gpu::shader_member* field(parameter_id id) const noexcept;
  [[nodiscard]] const resource_parameter_desc* resource(parameter_id id) const noexcept;
  /** 按默认值和本次覆盖打包。重复、未知或类型不符的参数导致整次失败。 */
  [[nodiscard]] material_result<caors::vector<std::byte>>
  pack(std::span<const parameter_edit> edits = {}) const;
  [[nodiscard]] layout_compatibility compare(const material_layout& next) const noexcept;
};
} // namespace granit::rendering
