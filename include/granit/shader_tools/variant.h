// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <granit/shader_tools/program.h>
#include <variant>

namespace granit::shader_tools {
struct feature_input {
  caors::guid guid;
  feature_source source{};
  std::uint32_t value;
  std::string_view location;
};
struct feature_value {
  caors::guid guid;
  std::uint32_t value;
  bool operator==(const feature_value&) const = default;
};
/** 单个 Shader 内的逻辑选择。目标、宏编码、工具版本和依赖另计入构建指纹。 */
struct variant_key {
  std::string program;
  std::vector<feature_value> features;
  bool operator==(const variant_key&) const = default;
};
struct projected_variant {
  variant_key key;
  std::vector<shader_macro> macros;
};
/** 只读检查重名、域、供值规则及引用，返回首个错误。所有视图仅在调用期间借用。 */
[[nodiscard]] caors::result<void, diagnostic> validate_definition(definition input);
/** 校验整份输入，只投影指定程序的离线维度。按 GUID 排序，返回值不借用输入。 */
[[nodiscard]] caors::result<projected_variant, diagnostic>
project_variant(definition input, symbol program, std::span<const feature_input> values);

/** 宿主生成代码的目标格式。 */
enum class target { spirv, wgsl };
struct target_profile {
  target format;
  std::string profile;
  bool operator==(const target_profile&) const = default;
};
/** 可作为入口类型实参的内置类型。 */
enum class generic_type { float32, float2, float3, float4, int32, uint32 };
/** 一个位置实参。值须与声明的标量类型一致，不做隐式数值转换。 */
using generic_argument = std::variant<generic_type, std::int32_t, std::uint32_t, bool>;
/** 按入口声明顺序提供全部泛型实参。每个阶段至多出现一次，编译时检查形参。 */
struct entry_specialization {
  stage execution;
  std::span<const generic_argument> arguments;
};
/** 输入只借用至 plan 返回。同一格式只能请求一次，目前仅支持 portable。 */
struct program_request {
  std::string_view program;
  std::span<const feature_input> inputs;
  std::span<const target_profile> targets;
  std::span<const entry_specialization> specializations{};
};
/** 已验证的只读计划。数据独立于创建会话，引用与视图在对象移动、赋值或销毁后失效。 */
class program_plan {
  friend class build_session;
  program_plan() = default;
  std::weak_ptr<const source_snapshot> creator_;
  projected_variant variant_;
  std::vector<target_profile> targets_;
  std::vector<entry_ref> entries_;
  std::vector<std::vector<generic_argument>> arguments_;
  caors::sha256_digest fingerprint_{};

public:
  /** 仅包含本 Program 消费的离线逻辑维度。 */
  const variant_key& key() const& { return variant_.key; }
  const variant_key& key() const&& = delete;
  /** 按格式排序的请求目标。 */
  std::span<const target_profile> targets() const& { return targets_; }
  std::span<const target_profile> targets() const&& = delete;
  /** 规范化的物理构建输入摘要，不含会话身份，不代替制品摘要。 */
  caors::sha256_digest fingerprint() const { return fingerprint_; }
};
} // namespace granit::shader_tools
