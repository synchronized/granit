// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/base/result.h>
#include <caors/base/sha256.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <granit/gpu/shader/stage.h>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>

namespace granit::shader_tools {
namespace detail {
struct validation_cache;
}
using stage = gpu::shader_stage;
struct diagnostic {
  caors::string location, message;
};
struct dependency {
  caors::string path, text;
};
/** 同步查询逻辑路径。空值表示缺失，成功后本次编译固定该路径的文本。 */
using include_resolver = std::function<std::optional<caors::string>(std::string_view)>;
/** 宿主传给 Slang 的整数宏，不接受任意编译选项。 */
struct shader_macro {
  caors::string name;
  std::uint32_t value;
  bool operator==(const shader_macro&) const = default;
};

/** 宿主构建错误所属步骤。 */
enum class step { read, analyze, resolve, plan, compile, validate };
struct build_error {
  step where;
  diagnostic detail;
  caors::string condition;
};
template <class T> using build_result = caors::result<T, build_error>;
/** 只读取逻辑路径。成功空值表示不存在，失败表示不可继续。 */
using source_reader = std::function<build_result<std::optional<caors::string>>(std::string_view)>;
/** 宿主保证同一修订的文件和缺失路径不变。引用捕获须活到会话结束。 */
struct source_snapshot {
  caors::sha256_digest revision;
  source_reader read;
};
/** 按模块和阶段检查未标注的普通函数，不改变源码。 */
struct entry_request {
  std::string_view module, function;
  stage execution = stage::vertex;
};
/** 显式条件须有唯一非空键，宏只借用到分析返回。 */
struct analysis_case {
  std::string_view key;
  std::span<const shader_macro> macros;
  std::span<const entry_request> explicit_entries{};
};
/** Slang 根模块中可反射的具名顶层声明。变量不等同于 GPU 绑定。 */
enum class declaration_kind { function, variable, type, generic, namespace_ };
struct declaration {
  declaration_kind kind;
  caors::string module, name, condition;
};
/** 根模块逻辑路径、函数名、类型签名和条件共同定位一个入口。 */
struct entry_ref {
  caors::string module, function, signature, condition;
  stage execution = stage::vertex;
  bool operator==(const entry_ref&) const = default;
};
/** 自持有的分析结果。视图在目录移动、赋值或销毁时失效。 */
class source_catalog {
  friend class build_session;
  source_catalog() = default;
  friend class shader_definition;
  struct condition_input {
    caors::string key;
    caors::vector<shader_macro> macros;
    struct explicit_entry {
      caors::string module, function;
      stage execution = stage::vertex;
    };
    caors::vector<explicit_entry> requests;
  };
  caors::vector<condition_input> conditions_;
  caors::vector<caors::string> modules_;
  caors::vector<declaration> declarations_;
  caors::vector<entry_ref> entries_;
  caors::vector<dependency> dependencies_;
  caors::sha256_digest revision_{}, snapshot_revision_{};

public:
  /** 分析的根模块，按请求顺序排列。 */
  std::span<const caors::string> modules() const& { return modules_; }
  std::span<const caors::string> modules() const&& = delete;
  /** 各条件下的顶层声明，包含未标注阶段的普通函数。 */
  std::span<const declaration> declarations() const& { return declarations_; }
  std::span<const declaration> declarations() const&& = delete;
  /** 按条件分别枚举标注及显式检查的入口，函数库可为空。 */
  std::span<const entry_ref> entries() const& { return entries_; }
  std::span<const entry_ref> entries() const&& = delete;
  /** 根和实际读取的依赖，每个逻辑路径保留一份文本。 */
  std::span<const dependency> dependencies() const& { return dependencies_; }
  std::span<const dependency> dependencies() const&& = delete;
  /** 覆盖快照修订、根顺序、条件、宏以及实际查询结果。 */
  caors::sha256_digest revision() const { return revision_; }
};

class shader_definition;
struct import_request;
struct program_request;
struct program_selection;
struct target_profile;
class program_plan;
struct program_artifact;
/** 可信宿主工具的绝对路径。所有目标需要 spirv-val，WGSL 另需 Tint。 */
struct validation_tools {
  std::filesystem::path spirv_val, tint;
  /** 宿主锁定的工具链与验证策略摘要。省略时只允许当前会话命中缓存。
   * 会话期间工具须保持不变。更换工具或策略须新建会话并更新摘要。 */
  std::optional<caors::sha256_digest> revision{};
  /** 可选的 spirv-opt 绝对路径。只优化交付的 SPIR-V，须纳入上述工具链摘要。 */
  std::filesystem::path spirv_opt{};
};

/** 同步宿主会话。仅限创建线程，禁止从读取回调重入、移动或销毁会话。 */
class build_session {
  friend struct detail::validation_cache;
  build_result<program_artifact> compile_impl(const program_plan&, detail::validation_cache*);
  friend class program_cache;
  std::shared_ptr<source_snapshot> snapshot_;
  std::thread::id thread_ = std::this_thread::get_id();
  bool active_{};
  validation_tools tools_;
  explicit build_session(source_snapshot snapshot)
      : snapshot_(std::make_shared<source_snapshot>(std::move(snapshot))) {}

public:
  build_session(build_session&&) noexcept = default;
  build_session& operator=(build_session&&) noexcept = default;
  /** 持有快照读取器。缺失读取器时失败。 */
  static build_result<build_session> open(source_snapshot snapshot, validation_tools tools = {});
  /** 空条件列表按无宏分析一次。任一模块失败时不返回部分目录。 */
  build_result<source_catalog> analyze(std::span<const std::string_view> roots,
                                       std::span<const analysis_case> cases = {});
  /** 在相同快照上复核全部配对及规则。请求与结果类型见 program.h。 */
  build_result<shader_definition> resolve(const source_catalog& catalog, import_request request);
  /** 显式切换唯一 default Program 的配对来源，保留原规则。
   * settings 非空表示自动转显式，反向须传空。对指定变体重新编译，核对已成功制品的
   * 入口、依赖、目标与接口。每个拟保留变体都应单独核对，全部成功后由宿主提交。 */
  [[nodiscard]] build_result<shader_definition>
  migrate_pairing(const source_catalog&, const shader_definition& previous,
                  std::span<const program_selection> settings, const program_request&,
                  const program_artifact& baseline);
  /** 投影逻辑变体并复核入口。请求与结果见 variant.h。 */
  build_result<program_plan> plan(const shader_definition& shader, program_request request);
  /** 在创建线程同步构建无条件的 default Program。输入只借用至返回。
   * 自动初次配对，任一阶段失败返回原始诊断。显式配对和缓存使用完整流程。 */
  build_result<program_artifact> compile_program(std::span<const std::string_view> roots,
                                                 std::span<const target_profile> targets);
  /** 同步联合链接并验证全部目标。仅接受本会话计划，失败不返回部分制品。 */
  build_result<program_artifact> compile(const program_plan& plan);
  /** 仅在创建线程且计划属于当前有效会话时为真。移动会话会转移身份。 */
  [[nodiscard]] bool owns(const program_plan& plan) const noexcept;
};
} // namespace granit::shader_tools
