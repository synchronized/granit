// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <granit/shader_tools/compiler.h>
#include <map>

namespace granit::shader_tools {
caors::result<caors::sha256_digest>
hlsl_build::input_digest(const caors::sha256_digest& toolchain) const noexcept {
  caors::sha256_hasher hash;
  // 长度前缀和数值均按小端 64 位编码，不依赖宿主字长或对象布局。
  auto number = [&](std::uint64_t value) {
    std::array<std::byte, 8> bytes{};
    for (auto& b : bytes) {
      b = static_cast<std::byte>(value & 255);
      value >>= 8;
    }
    return hash.update(bytes).ok();
  };
  auto text = [&](std::string_view value) {
    return number(value.size()) && hash.update(std::as_bytes(std::span(value))).ok();
  };
  // 改变编译选项、阶段编码或依赖解析规则时同步升级此标识。
  if (!text("granit.hlsl.spirv.v1/vulkan1.1/sm6.0/WX") || !hash.update(toolchain).ok() ||
      !text(path) || !text(source) || !text(entry) || !number(static_cast<unsigned>(target)) ||
      !number(macros.size()))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  for (auto& macro : macros)
    if (!text(macro.name) || !number(macro.value))
      return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  if (!number(shader.includes.size()))
    return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  for (auto& file : shader.includes)
    if (!text(file.path) || !text(file.text))
      return caors::unexpected{caors::error{caors::errc::invalid_argument}};
  return hash.digest();
}

caors::result<hlsl_build_result, diagnostic> hlsl_cache::compile(compile_input input,
                                                                 const include_resolver& resolve) {
  std::vector<shader_macro> macros(input.macros.begin(), input.macros.end());
  std::ranges::sort(macros, {}, &shader_macro::name);
  auto prior = std::ranges::find_if(entries_, [&](const auto& build) {
    return build->path == input.path && build->entry == input.entry &&
           build->target == input.target && build->macros == macros;
  });

  // 依赖检查和随后的编译必须看到相同内容。遇到变化后不再查询可能已移除的旧依赖。
  std::map<std::string, std::optional<std::string>, std::less<>> files;
  std::optional<diagnostic> error;
  auto read = [&](std::string_view path) -> const std::optional<std::string>& {
    if (auto it = files.find(path); it != files.end())
      return it->second;
    auto it = files.try_emplace(std::string(path)).first;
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
    return hlsl_build_result{entries_.front(), true};
  }
  if (error)
    return caors::unexpected{*error};

  input.macros = macros;
  auto result = compile_hlsl(input, read);
  if (error)
    return caors::unexpected{*error};
  if (result.failed())
    return caors::unexpected{result.error()};
  auto build = std::make_shared<hlsl_build>(
      hlsl_build{std::string(input.path), std::string(input.source), std::string(input.entry),
                 input.target, std::move(macros), std::move(result).value()});
  // 可选文件探测失败时，已加载文件清单不能完整描述输入，不缓存该结果。
  if (capacity_ &&
      std::ranges::all_of(files, [](const auto& item) { return item.second.has_value(); })) {
    entries_.push_front(build);
    if (prior != entries_.end())
      entries_.erase(prior);
    if (entries_.size() > capacity_)
      entries_.pop_back();
  }
  return hlsl_build_result{std::move(build), false};
}
} // namespace granit::shader_tools
