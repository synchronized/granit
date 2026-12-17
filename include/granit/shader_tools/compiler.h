// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/base/result.h>
#include <cstdint>
#include <functional>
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
/** UTF-8 逻辑文件名与源码，入口为 ASCII 标识符。使用相对路径，不能传编译选项。 */
struct compile_input {
  std::string_view path, source;
  stage target{};
  std::string_view entry = "main";
};
struct compiled_shader {
  std::vector<std::uint32_t> spirv;
  std::vector<dependency> includes;
};
/** 在调用线程同步编译 HLSL。输入只借用至返回。失败不交付部分制品。
 * 独立调用可并发，复用同一解析器时由调用方保证其并发安全。
 */
[[nodiscard]] caors::result<compiled_shader, diagnostic>
compile_hlsl(compile_input input, const include_resolver& resolve = {});

enum class resource_kind { uniform, texture_2d, sampler, storage };
/** count 为零表示计算 Storage 运行时数组，size 和 stride 均为单元素字节数。 */
struct field_layout {
  std::uint32_t offset, size, count, stride;
  bool operator==(const field_layout&) const = default;
};
struct resource_layout {
  std::uint32_t group, binding;
  resource_kind kind;
  std::vector<field_layout> fields;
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
 * 可用于比较 DXC 输出和由 Tint 从交付 WGSL 回译的检查制品。失败附带位置。
 */
[[nodiscard]] caors::result<portable_interface, diagnostic>
reflect_portable(std::span<const std::uint32_t> words);

/** 逻辑名称及调用方指定的诊断位置，定义与引用使用相同表示。 */
struct symbol {
  std::string_view name, location;
};
struct pass_definition {
  symbol id, state;
  std::span<const symbol> properties, variants;
};
struct definition {
  std::span<const symbol> properties, variants, states;
  std::span<const pass_definition> passes;
};
/** 只读检查重名和引用，返回首个错误。所有视图仅在调用期间借用。 */
[[nodiscard]] caors::result<void, diagnostic> validate_definition(definition input);
} // namespace granit::shader_tools
