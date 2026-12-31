// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../src/formats/shader/standard_program.h"
#include "../../src/standard/shader_programs.h"
#include "commands.h"

#include <algorithm>
#include <stdexcept>

namespace granit::cli {
namespace {
namespace standard = granit::detail::standard_program;
unsigned select_features(std::string_view list) {
  using namespace standard;
  if (list.empty())
    return ~0u;
  struct option {
    std::string_view name;
    unsigned flags;
  };
  constexpr option options[] = {
      {"skinning", skinning},
      {"vertex-animation", vertex_animation},
      {"unlit", unlit},
      {"forward", forward},
      {"base-color", base_color},
      {"pbr", pbr},
      {"shadow", shadow},
      {"ibl", ibl},
      {"sky", sky},
      {"canvas", canvas},
      {"debug", debug | canvas},
      {"picking", picking},
      {"post", post | tone},
      {"forward-renderer", combined | cast | sky | unlit | tone},
  };
  unsigned enabled = 0;
  for (;;) {
    auto comma = list.find(',');
    auto name = list.substr(0, comma);
    auto it = std::ranges::find(options, name, &option::name);
    if (it == std::end(options))
      throw std::runtime_error("未知的标准功能：" + std::string(name));
    enabled |= it->flags;
    if (comma == list.npos)
      break;
    list.remove_prefix(comma + 1);
  }
  // 贴图单独使用时默认直接光。协调器已有组合路径，无需额外编译直接光。
  if ((enabled & (shadow | ibl)) || ((enabled & (pbr | base_color)) && !(enabled & combined)))
    enabled |= forward;
  if (enabled & forward)
    enabled |= unlit;
  if (enabled & shadow)
    enabled |= cast;
  if ((enabled & shadow) && (enabled & ibl))
    enabled |= combined;
  return enabled;
}
}

std::string_view standard_inputs(const fs::path& root, std::string_view features,
                                 sources_map& sources, caors::vector<program>& programs) {
  auto enabled = select_features(features);
  using shader_tools::stage;
  auto directory = root / "granit/standard/slang";
  for (auto pair : standard::programs) {
    if ((enabled & pair.required) != pair.required)
      continue;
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
    // 裁剪后的源码目录可省略未引用的头。实际依赖缺失时由 Slang 定位引用。
    if (features.empty() || fs::exists(root / file))
      sources.emplace(file, read(root / file));
  }
  return standard::shader;
}
} // namespace granit::cli
