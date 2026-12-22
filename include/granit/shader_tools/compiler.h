// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include <caors/base/result.h>
#include <caors/containers/list.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <caors/identity/guid.h>
#include <cstdint>
#include <functional>
#include <granit/shader_tools/cache.h>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace granit::shader_tools {
/** UTF-8 逻辑文件名与源码，入口为 ASCII 标识符。使用相对路径，不能传编译选项。 */
struct compile_input {
  std::string_view path, source;
  stage execution = stage::vertex;
  std::string_view entry = "main";
  std::span<const shader_macro> macros{};
};
struct compiled_shader {
  caors::vector<std::uint32_t> spirv;
  caors::string wgsl;
  /** 已读取的 include 和 import 源码，按首次读取顺序保存。 */
  caors::vector<dependency> includes;
};
/** 在调用线程同步编译 Slang。输入只借用至返回。失败不交付部分制品。
 * 独立调用可并发，复用同一解析器时由调用方保证其并发安全。
 */
[[nodiscard]] caors::result<compiled_shader, diagnostic>
compile_slang(compile_input input, const include_resolver& resolve = {});

/** 固定 Slang 配置下的一次成功构建。源码、宏和 shader.includes 均由快照持有。 */
struct slang_build {
  caors::string path, source, entry;
  stage execution = stage::vertex;
  caors::vector<shader_macro> macros;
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
  caors::list<std::shared_ptr<const slang_build>> entries_;

public:
  explicit slang_cache(std::size_t capacity) : capacity_(capacity) {}
  /** 按路径、入口、阶段与整数宏定位，复核主源码和实际依赖。失败不替换旧快照。
   * 输入仅借用至返回。每条逻辑路径在一次调用中至多查询一次。 */
  [[nodiscard]] caors::result<slang_build_result, diagnostic>
  compile(compile_input input, const include_resolver& resolve = {});
};
} // namespace granit::shader_tools
