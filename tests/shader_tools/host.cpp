// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "../../src/shader_tools/artifact.h"
#include "../support/shaders/matrix_material.h"
#include "emit.h"
#include <algorithm>
#include <caors/containers/map.h>
#include <caors/containers/string.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <granit/shader_tools/compiler.h>
#include <granit/shader_tools/library.h>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <type_traits>

namespace {
using namespace granit::shader_tools;
using granit::gpu::binding_kind;
using granit::gpu::shader_format;
static_assert(std::is_same_v<stage, granit::gpu::shader_stage>);
static_assert(std::is_same_v<decltype(target_profile::format), granit::gpu::shader_format>);
static_assert(std::is_same_v<decltype(resource_layout::kind), granit::gpu::binding_kind>);
constexpr auto graphics = stage::vertex | stage::fragment;
static_assert(!std::is_convertible_v<decltype(graphics), stage>);
static_assert(graphics.contains(stage::vertex) && graphics.contains(stage::fragment));
static_assert(!graphics.contains(stage::compute));
static_assert((graphics | stage::compute).contains(stage::compute));
namespace fs = std::filesystem;
void check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}
caors::string read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input.good())
    throw std::runtime_error("无法读取测试输入 " + path.string());
  return {std::istreambuf_iterator<char>(input), {}};
}
#include "archive_inputs.inc"
#include "artifacts.inc"
#include "definitions.inc"
#include "discovery.inc"
#include "generation.inc"
#include "program_cache.inc"
}
int main(int argc, char** argv) try {
  if (argc == 3 && std::string_view(argv[1]) == "--standard-stages") {
    extract_standard(argv[2]);
    return 0;
  }
  if (argc == 7 && std::string_view(argv[1]) == "--fixtures") {
    build_fixtures(argv[2], argv[3], {argv[4], argv[5]}, argv[6]);
    return 0;
  }
  if (argc == 5 && std::string_view(argv[1]) == "--reload") {
    reload_assets({argv[2], argv[3]}, argv[4]);
    return 0;
  }
  if (argc == 4 && std::string_view(argv[1]) == "--cache") {
    program_cache_contract({argv[2], argv[3]});
    return 0;
  }
  if (argc == 4 && std::string_view(argv[1]) == "--program") {
    archive_inputs({argv[2], argv[3]});
    artifacts({argv[2], argv[3]});
    return 0;
  }
  if (argc > 3 && std::string_view(argv[1]) == "--probe") {
    fs::path root = argv[2];
    std::ofstream out(root / "probe_entries.h");
    out.exceptions(std::ios::badbit | std::ios::failbit);
    for (int i = 3; i < argc; ++i) {
      caors::string entry = argv[i];
      auto paired = reflect_portable_pair(read_words(root / (entry + ".spirv")),
                                          read_words(root / (entry + ".rt.spv")));
      if (paired.failed())
        throw std::runtime_error((paired.error().location + " " + paired.error().message).c_str());
      auto& info = paired.value();
      if (entry == "meshVS" || entry == "shadeFS")
        check(info.entry == entry && info.resources.size() == 2, "四组接口缺失");
      if (entry == "meshVS") {
        auto& objects = info.resources[1];
        check(objects.group == 3 && objects.binding == 0 && objects.min_size == 80 &&
                  objects.kind == binding_kind::read_only_storage && objects.fields.empty(),
              "只读对象表布局错误");
      }
      emit(out, entry, info);
    }
    out.close();
    return 0;
  }
  if (argc == 3 && std::string_view(argv[1]) == "--compare") {
    compare(argv[2]);
    return 0;
  }
  check(argc == 3 || argc == 4, "需要输入目录、标准着色器根目录，可追加输出目录");
  fs::path root = argv[1];
  object_table_contract();
  slang_contract();
  cache_contract();
  discovery();
  pairings();
  planning();
  definitions(root, argc == 4 ? fs::path(argv[3]) : fs::path{});
  check(compile_slang({"-help", "void main() {}", stage::compute}).failed(), "文件名被解释为选项");
  auto broken = compile_slang({"broken.slang", "float4 main( {", stage::vertex});
  check(broken.failed() && broken.error().message.find("broken.slang") != caors::string::npos,
        "缺少源位置");
  auto source = read(root / "triangle.slang");
  auto missing = compile_slang({"triangle.slang", source, stage::vertex});
  check(missing.failed() && missing.error().message.find("color.slangh") != caors::string::npos,
        "未报告缺失依赖");
  fs::path headers = argv[2];
  // 非标准样例保留单入口接口回归，覆盖不支持的物理布局等负例。
  std::size_t calls = 0;
  auto resolve = [&](std::string_view name) -> std::optional<caors::string> {
    ++calls;
    if (name == "granit/standard/slang/effects.slangh" ||
        name == "granit/standard/slang/surface.slangh" ||
        name == "granit/standard/slang/lighting.slangh" ||
        name == "granit/standard/slang/pbr.slangh")
      return read(headers / name);
    if (name == "granit/standard/slang/cast.slangh")
      return read(headers / name);
    if (name != "color.slangh" && name != "mask.slangh")
      return {};
    return read(root / name);
  };
  for (auto [name, target] : {std::pair{"triangle", stage::vertex},
                              {"distant", stage::vertex},
                              {"sample_views", stage::fragment},
                              {"mirrored_slope", stage::vertex},
                              {"sample", stage::fragment},
                              {"sample_moved", stage::fragment},
                              {"mask_color", stage::fragment},
                              {"mask_depth", stage::fragment},
                              {"mask_shadow", stage::fragment},
                              {"mask_probe", stage::fragment},
                              {"lit", stage::fragment},
                              {"custom", stage::fragment},
                              {"empty", stage::compute},
                              {"strides", stage::compute},
                              {"unsupported", stage::compute},
                              {"mixed", stage::fragment},
                              {"dynamic", stage::compute}}) {
    auto file = caors::string(name) + ".slang";
    auto text = read(root / file);
    calls = 0;
    auto result = compile_slang({file, text, target}, resolve);
    if (result.failed())
      throw std::runtime_error(result.error().message.c_str());
    auto& output = result.value();
    const auto expected = file == "lit.slang" ? 4u
                          : file == "mask_shadow.slang"
                              ? 2u
                              : (file == "sample_views.slang" || file == "custom.slang" ||
                                         file == "mask_color.slang" || file == "mask_depth.slang" ||
                                         target == stage::vertex
                                     ? 1u
                                     : 0u);
    check(output.includes.size() == expected && calls == expected, "依赖数量错误或重复查询");
    if (argc == 4) {
      std::ofstream f(fs::path(argv[3]) / (caors::string(name) + ".spv"), std::ios::binary);
      f.write(reinterpret_cast<const char*>(output.spirv.data()),
              static_cast<std::streamsize>(output.spirv.size() * 4));
      f.close();
      check(f.good(), "写入失败");
      std::ofstream web(fs::path(argv[3]) / (caors::string(name) + ".wgsl"), std::ios::binary);
      web << output.wgsl;
      web.close();
      check(web.good(), "写入 WGSL 失败");
    }
  }
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
