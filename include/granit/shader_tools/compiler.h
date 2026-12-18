// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/base/result.h>
#include <caors/base/sha256.h>
#include <caors/identity/guid.h>
#include <cstdint>
#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace granit::shader_tools {
enum class stage { vertex, fragment, compute };
struct diagnostic {
  std::string location, message;
};
struct dependency {
  std::string path, text;
};
/** 同步查询逻辑路径。空值表示缺失，成功后本次编译固定该路径的文本。 */
using include_resolver = std::function<std::optional<std::string>(std::string_view)>;
/** 宿主传给 Slang 的整数宏，不接受任意编译选项。 */
struct shader_macro {
  std::string name;
  std::uint32_t value;
  bool operator==(const shader_macro&) const = default;
};
/** UTF-8 逻辑文件名与源码，入口为 ASCII 标识符。使用相对路径，不能传编译选项。 */
struct compile_input {
  std::string_view path, source;
  stage target{};
  std::string_view entry = "main";
  std::span<const shader_macro> macros{};
};
struct compiled_shader {
  std::vector<std::uint32_t> spirv;
  std::string wgsl;
  /** 已读取的 include 和 import 源码，按首次读取顺序保存。 */
  std::vector<dependency> includes;
};
/** 在调用线程同步编译 Slang。输入只借用至返回。失败不交付部分制品。
 * 独立调用可并发，复用同一解析器时由调用方保证其并发安全。
 */
[[nodiscard]] caors::result<compiled_shader, diagnostic>
compile_slang(compile_input input, const include_resolver& resolve = {});

/** 固定 Slang 配置下的一次成功构建。源码、宏和 shader.includes 均由快照持有。 */
struct slang_build {
  std::string path, source, entry;
  stage target;
  std::vector<shader_macro> macros;
  compiled_shader shader;
  /** 传入实际宿主工具链摘要，计算双目标物理输入摘要，不包含资产身份。 */
  [[nodiscard]] caors::result<caors::sha256_digest>
  input_digest(const caors::sha256_digest& toolchain) const noexcept;
};
struct slang_build_result {
  std::shared_ptr<const slang_build> build;
  bool reused;
};
/** 单宿主线程使用，不可重入。按最近使用顺序保留指定数量的成功变体。
 * 仅复用当前进程的 Slang 输出。淘汰不影响外部快照，容量为零时始终编译。 */
class slang_cache {
  std::size_t capacity_;
  std::list<std::shared_ptr<const slang_build>> entries_;

public:
  explicit slang_cache(std::size_t capacity) : capacity_(capacity) {}
  /** 按路径、入口、阶段与整数宏定位，复核主源码和实际依赖。失败不替换旧快照。
   * 输入仅借用至返回。每条逻辑路径在一次调用中至多查询一次。 */
  [[nodiscard]] caors::result<slang_build_result, diagnostic>
  compile(compile_input input, const include_resolver& resolve = {});
};

enum class resource_kind { uniform, texture_2d, sampler, storage, read_only_storage };
/** 物理字段类型。逻辑参数身份和类型转换由材质定义决定。 */
enum class scalar_kind { float32, int32, uint32 };
/** size 为整个字段的字节数。count 为零表示计算 Storage 运行时数组，此时 size 为步长。 */
struct field_layout {
  std::uint32_t offset, size, count, stride;
  std::string name{};
  scalar_kind scalar{};
  std::uint32_t lanes{1};
  [[nodiscard]] std::uint32_t element_size() const noexcept { return lanes * 4; }
  [[nodiscard]] std::uint32_t alignment() const noexcept {
    return (count && stride) || lanes >= 3 ? 16u : element_size();
  }
  bool operator==(const field_layout&) const = default;
};
/** min_size 为最小绑定字节数。顶点只读对象表用一个记录的步长，fields 留空。 */
struct resource_layout {
  std::uint32_t group, binding;
  resource_kind kind;
  std::vector<field_layout> fields;
  std::string name{};
  std::uint32_t min_size{};
  bool operator==(const resource_layout&) const = default;
};
struct portable_interface {
  std::string entry;
  stage target{};
  std::uint32_t workgroup[3]{};
  std::vector<resource_layout> resources;
  bool operator==(const portable_interface&) const = default;
};
/** 从已验证的单入口 SPIR-V 读取物理绑定与字节布局。仅覆盖首版可移植子集。
 * 返回各自的物理类型与名称。跨目标比较使用 reflect_portable_pair。失败附带位置。
 */
[[nodiscard]] caors::result<portable_interface, diagnostic>
reflect_portable(std::span<const std::uint32_t> words);

/** 核对已验证的 Slang SPIR-V 与同入口 WGSL 回译得到的 SPIR-V。
 * 成功返回自持有的原生字段名、物理类型和两端通用的绑定布局。失败不返回部分接口。
 * 调用方负责保证回译输入来自实际交付的 WGSL。此函数不检查顶点输入输出位置。
 */
[[nodiscard]] caors::result<portable_interface, diagnostic>
reflect_portable_pair(std::span<const std::uint32_t> native, std::span<const std::uint32_t> web);

/** 逻辑名称及调用方指定的诊断位置，定义与引用使用相同表示。 */
struct symbol {
  std::string_view name, location;
};
/** 此处仅描述已确认由离线宏实现的有限选择。 */
enum class feature_source { unknown, material, geometry, technique, profile };
struct feature_encoding {
  std::uint32_t value, macro_value;
};
/** GUID 为逻辑身份，名称只供本定义内引用。无默认值时消费该维度的程序必须显式供值。 */
struct feature_definition {
  symbol id;
  caors::guid guid;
  feature_source source{};
  std::string_view macro;
  std::span<const feature_encoding> domain;
  std::optional<std::uint32_t> default_value{};
};
/** 未确认的消费集合禁止发布。保守集合须由导入方保证覆盖全部可能消费。 */
enum class feature_scope { unknown, exact, conservative };
struct program_definition {
  symbol id;
  std::span<const symbol> offline_features;
  feature_scope scope{};
};
struct pass_definition {
  symbol id, state;
  std::span<const symbol> properties;
  symbol program;
};
struct definition {
  std::span<const symbol> properties;
  std::span<const feature_definition> features;
  std::span<const symbol> states;
  std::span<const pass_definition> passes;
  std::span<const program_definition> programs;
};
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
} // namespace granit::shader_tools
