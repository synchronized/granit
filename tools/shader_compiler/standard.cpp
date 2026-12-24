// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../src/formats/shader/standard_program.h"
#include "../../src/standard/shader_programs.h"
#include "commands.h"

namespace granit::cli {
std::string_view standard_inputs(const fs::path& root, sources_map& sources,
                                 caors::vector<program>& programs) {
  namespace standard = granit::detail::standard_program;
  using shader_tools::stage;
  auto directory = root / "granit/standard/slang";
  for (auto pair : standard::programs) {
    program p{standard::name(pair.vertex, pair.fragment), {}, pair.vertex, pair.fragment};
    auto add = [&](std::string_view name, stage execution) {
      auto file = caors::string(name) + ".slang";
      auto it = sources.find(file);
      if (it == sources.end())
        it = sources.emplace(file, read(directory / file)).first;
      // 模块名借用有序表的稳定键，直到所有程序编译结束。
      p.entries.push_back({it->first, "main", execution});
    };
    add(pair.vertex, stage::vertex);
    // 保留逻辑程序与阶段别名，两种 Alpha 模式从同一模块生成。
    auto fragment = pair.fragment;
    if (fragment.ends_with("_blend"))
      fragment.remove_suffix(6);
    add(fragment, stage::fragment);
    programs.push_back(std::move(p));
  }
  for (auto name : standard::headers) {
    auto file = caors::string("granit/standard/slang/") + caors::string(name) + ".slangh";
    sources.emplace(file, read(root / file));
  }
  return standard::shader;
}
} // namespace granit::cli
