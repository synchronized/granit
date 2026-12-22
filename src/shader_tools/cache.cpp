// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "input_hash.h"
#include <algorithm>
#include <caors/containers/map.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/shader_tools/compiler.h>

namespace granit::shader_tools {
caors::result<caors::sha256_digest>
slang_build::input_digest(const caors::sha256_digest& toolchain) const noexcept {
  detail::input_hash digest;
  // 改变编译选项、阶段编码或依赖解析规则时同步升级此标识。
  if (!digest.text("granit.slang.dual.v1/spirv_1_3/wgsl/entry/WX") ||
      !digest.hash.update(toolchain).ok() || !digest.text(path) || !digest.text(source) ||
      !digest.text(entry) || !digest.stage(execution) || !digest.number(macros.size()))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  for (auto& macro : macros)
    if (!digest.text(macro.name) || !digest.number(macro.value))
      return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  if (!digest.number(shader.includes.size()))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  for (auto& file : shader.includes)
    if (!digest.text(file.path) || !digest.text(file.text))
      return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return digest.hash.digest();
}

caors::result<slang_build_result, diagnostic>
slang_cache::compile(compile_input input, const include_resolver& resolve) {
  caors::vector<shader_macro> macros(input.macros.begin(), input.macros.end());
  std::ranges::sort(macros, {}, &shader_macro::name);
  auto prior = std::ranges::find_if(entries_, [&](const auto& build) {
    return build->path == input.path && build->entry == input.entry &&
           build->execution == input.execution && build->macros == macros;
  });

  // 依赖检查和随后的编译必须看到相同内容。遇到变化后不再查询可能已移除的旧依赖。
  caors::map<caors::string, std::optional<caors::string>, std::less<>> files;
  std::optional<diagnostic> error;
  auto read = [&](std::string_view path) -> const std::optional<caors::string>& {
    if (auto it = files.find(path); it != files.end())
      return it->second;
    auto it = files.try_emplace(caors::string(path)).first;
    try {
      if (resolve)
        it->second = resolve(path);
    } catch (...) {
      error = diagnostic{it->first, "读取着色器依赖失败"};
    }
    return it->second;
  };
  if (prior != entries_.end() && (*prior)->source == input.source &&
      std::ranges::all_of((*prior)->shader.includes,
                          [&](const dependency& file) { return read(file.path) == file.text; })) {
    entries_.splice(entries_.begin(), entries_, prior);
    return slang_build_result{entries_.front(), true};
  }
  if (error)
    return caors::unexpected{*error};

  input.macros = macros;
  auto result = compile_slang(input, read);
  if (error)
    return caors::unexpected{*error};
  if (result.failed())
    return caors::unexpected{result.error()};
  auto build = std::make_shared<slang_build>(slang_build{
      caors::string(input.path), caors::string(input.source), caors::string(input.entry),
      input.execution, std::move(macros), std::move(result).value()});
  // 可选文件探测失败时，已加载文件清单不能完整描述输入，不缓存该结果。
  if (capacity_ &&
      std::ranges::all_of(files, [](const auto& item) { return item.second.has_value(); })) {
    entries_.push_front(build);
    if (prior != entries_.end())
      entries_.erase(prior);
    if (entries_.size() > capacity_)
      entries_.pop_back();
  }
  return slang_build_result{std::move(build), false};
}
} // namespace granit::shader_tools
