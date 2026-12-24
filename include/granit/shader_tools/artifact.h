// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/gpu/shader/artifact.h>
#include <granit/gpu/shader/reflection.h>
#include <granit/shader_tools/reflection.h>
#include <granit/shader_tools/variant.h>
#include <variant>

namespace granit::shader_tools {
namespace detail {
struct artifact_validator;
}
/** 入口使用的有符号 32 位管线特化项。声明名为逻辑键，编号仅适用于本目标阶段。 */
struct specialization_constant {
  caors::string name;
  std::uint32_t id{};
  std::int32_t default_value{};
  /** 名称借用至原对象修改或销毁。 */
  [[nodiscard]] gpu::reflected_constant view() const& noexcept { return {name, id, default_value}; }
  gpu::reflected_constant view() const&& = delete;
  bool operator==(const specialization_constant&) const = default;
};
/** 单阶段实际入口、代码和该目标的物理反射。 */
struct entry_artifact {
  entry_ref source;
  caors::string emitted_name;
  using payload = std::variant<caors::vector<std::uint32_t>, caors::string>;

private:
  friend class build_session;
  friend struct detail::artifact_validator;
  payload code_;
  caors::vector<generic_argument> arguments_;

public:
  /** 用于检查或导出编译结果，借用至原对象修改或销毁。 */
  [[nodiscard]] const payload& code() const& noexcept { return code_; }
  const payload& code() const&& = delete;
  /** 已应用的编译期泛型实参，按形参顺序保存。借用至本入口移动、赋值或销毁。 */
  [[nodiscard]] std::span<const generic_argument> arguments() const& noexcept { return arguments_; }
  std::span<const generic_argument> arguments() const&& = delete;
  portable_interface layout;
  /** WGSL 与同源 SPIR-V 核对后的接口。保留回译可能合并的原始成员。 */
  std::optional<portable_interface> paired_layout{};
  /** 按声明名排序。WGSL 使用原始目标的元数据，回译可能丢失特化项。 */
  caors::vector<specialization_constant> constants{};
  /** 仅供已验证的目标制品使用。载荷借用至原对象修改或销毁，不包含反射。 */
  [[nodiscard]] gpu::shader_code code_view() const& noexcept;
  gpu::shader_code code_view() const&& = delete;
};
/** 将未修改的成功编译入口编码为独立运行时制品。输入只借用至返回。
 * 仅携带目标代码、实际入口及 GPU 所需布局。逻辑名称与交付策略由调用方指定。 */
[[nodiscard]] caors::result<caors::vector<std::byte>, diagnostic>
encode_stage(const entry_artifact& entry);

/** 已验证目标，摘要覆盖格式、配置、阶段和实际代码。 */
struct target_artifact {
  target_profile profile;
  caors::vector<entry_artifact> entries;
  caors::sha256_digest digest;
};
/** 首次查询顺序。空摘要表示查找时该路径不存在。 */
struct source_lookup {
  caors::string path;
  std::optional<caors::sha256_digest> content;
};
/** 所有请求目标共同成功后返回。代码、布局及实际读取的源码均由结果持有。 */
struct program_artifact {
  variant_key key;
  caors::vector<target_artifact> targets;
  caors::vector<dependency> dependencies;
  caors::sha256_digest fingerprint;
  caors::vector<source_lookup> lookups{};
};
} // namespace granit::shader_tools
