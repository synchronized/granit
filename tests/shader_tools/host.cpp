// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <granit/shader_tools/compiler.h>
#include <iostream>
#include <stdexcept>

namespace {
using namespace granit::shader_tools;
namespace fs = std::filesystem;
void check(bool ok, const char* message) {
  if (!ok)
    throw std::runtime_error(message);
}
std::string read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input.good())
    throw std::runtime_error("无法读取测试输入 " + path.string());
  return {std::istreambuf_iterator<char>(input), {}};
}
auto inspect(const fs::path& path) {
  auto bytes = read(path);
  check(bytes.size() % 4 == 0, "未对齐的 SPIR-V");
  std::vector<std::uint32_t> words(bytes.size() / 4);
  std::memcpy(words.data(), bytes.data(), bytes.size());
  return reflect_portable(words);
}
void compare(const fs::path& root) {
  for (auto name : {"triangle",      "mesh",           "forward",      "pick_vertex",
                    "canvas_world",  "canvas_vertex",  "canvas_image", "canvas_solid",
                    "fullscreen",    "fxaa",           "encode_srgb",  "filmic",
                    "forward_blend", "shadowed_blend", "ibl_blend",    "shadow_ibl_blend",
                    "cast",          "sky_vertex",     "sky",          "ibl",
                    "shadow_ibl",    "shadowed",       "distant",      "sample",
                    "sample_moved",  "mask_color",     "mask_depth",   "mask_shadow",
                    "mask_probe",    "unlit",          "lit",          "custom",
                    "empty",         "strides",        "unsupported",  "dynamic"}) {
    auto a = inspect(root / (std::string(name) + ".spv"));
    auto b = inspect(root / (std::string(name) + ".rt.spv"));
    if (std::string_view(name) == "unsupported") {
      check(a.failed() && b.failed() && a.error().location == "main [0][0]" &&
                b.error().location == a.error().location,
            "缺少 Storage 位置诊断");
      continue;
    }
    if (a.failed())
      throw std::runtime_error(std::string(name) + ": " + a.error().message);
    if (b.failed())
      throw std::runtime_error(std::string(name) + " WGSL: " + b.error().message);
    auto& info = a.value();
    std::string_view id = name;
    if (id.ends_with("_blend"))
      id.remove_suffix(6);
    bool ibl = id == "ibl" || id == "shadow_ibl";
    bool shadow = id == "shadowed" || id == "shadow_ibl";
    bool lit = ibl || shadow || id == "lit" || id == "forward";
    if (id == "canvas_image") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::texture_2d, {}},
                                               {0, 1, resource_kind::sampler, {}}};
      check(info.target == stage::fragment && info.resources == expected, "画布采样布局不匹配");
    }
    if (id == "pick_vertex" || id == "canvas_world" || id == "canvas_vertex" ||
        id == "canvas_solid")
      check(info.resources.empty() &&
                info.target == (id != "canvas_solid" ? stage::vertex : stage::fragment),
            "画布接口不匹配");
    if (id == "filmic" || id == "fxaa" || id == "encode_srgb") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::texture_2d, {}},
                                               {0, 1, resource_kind::uniform, {{0, 16, 1, 16}}}};
      check(info.resources == expected && info.target == stage::fragment, "色调映射布局不匹配");
    }
    if (lit || id == "unlit" || id == "custom" || id == "sky") {
      std::vector<resource_layout> expected;
      if (id != "sky")
        expected.push_back(
            {0, 0, resource_kind::uniform, {{0, 16, 1, 0}, {16, 16, 1, 0}, {32, 16, 1, 0}}});
      if (lit)
        expected.push_back({0, 1, resource_kind::uniform, {{0, 1040, 65, 16}}});
      if (shadow) {
        expected.push_back({0, 2, resource_kind::uniform, {{0, 320, 20, 16}}});
        for (unsigned i = 3; i <= 6; ++i)
          expected.push_back({0, i, resource_kind::texture_2d, {}});
      }
      if (ibl || id == "sky") {
        expected.push_back({0, 7, resource_kind::uniform, {{0, 96, 6, 16}}});
        expected.push_back({0, 8, resource_kind::texture_2d, {}});
      }
      check(info.target == stage::fragment && info.resources == expected, "标准材质的布局不匹配");
      // Tint 回译把三个连续向量表示为同一 48 字节块。只接受已核对的等距布局。
      auto round_trip = b.value();
      std::vector<resource_layout> packed = {{0, 0, resource_kind::uniform, {{0, 48, 3, 16}}}};
      if (expected.size() > 1)
        packed.insert(packed.end(), expected.begin() + 1, expected.end());
      if (round_trip.resources == packed)
        round_trip.resources = expected;
      check(info == round_trip && info.entry == "main", "标准材质回译接口不一致");
      continue;
    }
    if (id.starts_with("mask_")) {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::uniform, {{0, 16, 1, 0}}}};
      if (id != "mask_probe") {
        expected[0].fields.push_back({16, 16, 1, 0});
        expected.push_back({0, 1, resource_kind::texture_2d, {}});
      }
      check(info.target == stage::fragment && info.resources == expected, "裁剪接口不匹配");
      // Tint 将连续 float4 回译为同一等距数组，核对完整布局后再比较其他字段。
      auto packed = expected;
      auto count = id == "mask_probe" ? 1u : 2u;
      packed[0].fields = {{0, 16 * count, count, 16}};
      auto reflected = b.value();
      if (reflected.resources == packed)
        reflected.resources = expected;
      check(info == reflected && info.entry == "main", "裁剪回译接口不一致");
      continue;
    }
    check(info == b.value() && info.entry == "main", "双目标接口不一致");
    if (std::string_view(name) == "mesh" || std::string_view(name) == "triangle" ||
        std::string_view(name) == "distant")
      check(info.target == stage::vertex && info.resources.empty(), "顶点接口不匹配");
    if (std::string_view(name) == "empty")
      check(info.target == stage::compute && info.resources.empty() && info.workgroup[0] == 1 &&
                info.workgroup[1] == 1 && info.workgroup[2] == 1,
            "计算接口不匹配");
    if (std::string_view(name) == "strides") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::storage, {{0, 4, 0, 4}}},
                                               {0, 1, resource_kind::storage, {{0, 8, 0, 8}}}};
      check(info.resources == expected, "标量或二分量向量步长不匹配");
    }
    if (std::string_view(name) == "dynamic") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::storage, {{0, 16, 0, 16}}}};
      check(info.target == stage::compute && info.workgroup[0] == 8 && info.workgroup[1] == 1 &&
                info.workgroup[2] == 1 && info.resources == expected,
            "运行时数组接口不匹配");
    }
    if (id == "sample_moved") {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::uniform, {{0, 16, 1, 16}}},
                                               {0, 3, resource_kind::texture_2d, {}},
                                               {0, 4, resource_kind::texture_2d, {}},
                                               {0, 5, resource_kind::sampler, {}}};
      check(info.target == stage::fragment && info.resources == expected, "迁移采样布局不匹配");
    }
    if (std::string_view(name) == "sample") {
      check(info.target == stage::fragment, "片元阶段不匹配");
      std::vector<resource_layout> expected = {{0, 0, resource_kind::uniform, {{0, 16, 1, 16}}},
                                               {0, 1, resource_kind::texture_2d, {}},
                                               {0, 2, resource_kind::sampler, {}}};
      check(info.resources == expected, "颜色、纹理或采样器不匹配");
    }
  }
}
void slang_contract() {
  const char* source = R"(
import palette;
struct Block { float4 value; };
[vk::binding(0, 2)] ConstantBuffer<Block> material;
[vk::binding(0, 1)] ConstantBuffer<Block> light;
float4 paint() : SV_Target0 { return shade(material.value * light.value); }
)";
  std::string module = "public float4 shade(float4 v) { return v; }";
  auto resolve = [&](std::string_view name) -> std::optional<std::string> {
    if (name == "palette.slang")
      return module;
    return {};
  };
  slang_cache cache(2);
  compile_input input{"shade.slang", source, stage::fragment, "paint"};
  auto result = cache.compile(input, resolve);
  if (result.failed())
    throw std::runtime_error(result.error().message);
  auto& shader = result.value().build->shader;
  check(shader.includes.size() == 1 && shader.includes.front().path == "palette.slang",
        "未跟踪 import");
  auto reflected = reflect_portable(shader.spirv);
  check(reflected.ok() && reflected.value().entry == "paint" &&
            reflected.value().resources.size() == 2 && reflected.value().resources[0].group == 1 &&
            reflected.value().resources[1].group == 2 &&
            shader.wgsl.find("fn paint(") != shader.wgsl.npos,
        "多组绑定或入口名不一致");
  check(cache.compile(input, resolve).value().reused, "未复用 import");
  module = "public float4 shade(float4 v) { return 1-v; }";
  auto changed = cache.compile(input, resolve).value();
  check(!changed.reused && changed.build->shader.wgsl != shader.wgsl &&
            changed.build->shader.spirv != shader.spirv,
        "import 变化未更新双目标");
  check(cache.compile(input).failed(), "缺失模块仍然成功");
  check(compile_slang({"../bad.slang", source, stage::fragment, "paint"}, resolve).failed(),
        "根路径越界");
}
void cache_contract() {
  slang_cache cache(2);
  std::string source = "#include \"parent.slangh\"\n[shader(\"fragment\")] float4 main() : "
                       "SV_Target0 { return shade(); }";
  std::string parent = "#include \"nested.slangh\"";
  std::optional<std::string> nested = "float4 shade() { return 1; }";
  unsigned calls = 0;
  auto read_file = [&](std::string_view name) -> std::optional<std::string> {
    ++calls;
    if (name == "parent.slangh")
      return parent;
    if (name == "nested.slangh")
      return nested;
    return {};
  };
  compile_input input{"a.slang", source, stage::fragment};
  auto build = [&] { return cache.compile(input, read_file); };
  auto first = build().value();
  check(!first.reused && first.build->shader.includes.size() == 2, "缺少嵌套依赖");
  const caors::sha256_digest tools{std::byte{1}};
  auto digest = first.build->input_digest(tools).value();
  check(digest != first.build->input_digest({std::byte{2}}).value(), "工具链变化未改变摘要");
  auto original = nested;
  nested.reset();
  check(build().failed(), "删除依赖后错误复用");
  nested = "invalid";
  check(build().failed(), "损坏依赖后错误复用");
  nested = original;
  check(build().value().build == first.build, "失败覆盖了旧制品");
  check(cache.compile(input).failed(), "未提供解析器时使用了旧依赖");
  auto broken =
      cache.compile(input, [](std::string_view) -> std::optional<std::string> { throw 1; });
  check(broken.failed() && broken.error().location == "parent.slangh", "解析异常缺少依赖位置");
  nested = "float4 shade() { return 0; }";
  calls = 0;
  auto changed = build().value();
  check(!changed.reused && calls == 2 && changed.build->shader.spirv != first.build->shader.spirv,
        "嵌套依赖变化未更新");
  check(changed.build->input_digest(tools).value() != digest, "依赖变化未改变摘要");
  parent = *nested;
  calls = 0;
  check(build().value().build->shader.includes.size() == 1 && calls == 1, "仍读取已移除的间接依赖");
  input.target = stage::compute;
  check(build().failed(), "不同阶段错误命中");
  input.target = stage::fragment;
  input.path = "b.slang";
  auto second = build().value();
  check(!second.reused, "不同路径错误命中");
  auto other = slang_cache(1).compile(input, read_file).value();
  check(second.build->input_digest(tools).value() == other.build->input_digest(tools).value(),
        "相同输入跨缓存摘要不同");
  input.path = "a.slang";
  check(build().value().reused, "第二个变体导致提前淘汰");
  input.path = "c.slang";
  check(!build().value().reused, "新路径错误命中");
  input.path = "b.slang";
  check(!build().value().reused && first.build->path == "a.slang", "淘汰顺序或快照寿命错误");
  slang_cache disabled(0);
  check(!disabled.compile(input, read_file).value().reused &&
            !disabled.compile(input, read_file).value().reused,
        "容量为零仍复用");
}
void definitions(const fs::path& root, const fs::path& output) {
  using enum feature_source;
  constexpr auto alpha = caors::guid::from_bytes({1});
  constexpr auto detail_id = caors::guid::from_bytes({2});
  feature_encoding mask[] = {{1, 7}, {0, 0}}, detail_values[] = {{0, 0}, {1, 1}};
  feature_definition features[] = {
      {{"Detail", "F2"}, detail_id, material, "LEAF_DETAIL", detail_values, 0},
      {{"AlphaTest", "F1"}, alpha, material, "LEAF_ALPHA", mask}};
  symbol properties[] = {{"tint", "P1"}}, states[] = {{"opaque", "S1"}};
  symbol both[] = {features[0].id, features[1].id};
  program_definition programs[] = {{{"color", "C"}, both, feature_scope::exact},
                                   {{"depth", "D"}, {both + 1, 1}, feature_scope::exact},
                                   {{"shadow", "S"}, {both + 1, 1}, feature_scope::conservative}};
  pass_definition passes[] = {{{"base", "pass"}, states[0], properties, programs[0].id}};
  definition desc{properties, features, states, passes, programs};
  feature_input values[] = {{detail_id, material, 0, "detail"}, {alpha, material, 0, "mode"}};
  auto project = [&](std::size_t index) {
    return project_variant(desc, programs[index].id, values);
  };
  slang_cache cache(8);
  unsigned reads = 0;
  auto source = read(root / "leaf.slang");
  auto include = read(root / "mask.slangh");
  auto resolve = [&](std::string_view name) -> std::optional<std::string> {
    if (name == "mask.slangh") {
      ++reads;
      return include;
    }
    return {};
  };
  std::vector<variant_key> seen;
  std::vector<std::uint32_t> previous_color;
  for (unsigned a : {0u, 1u}) {
    values[1].value = a;
    for (unsigned d : {0u, 1u}) {
      values[0].value = d;
      for (auto& program : programs) {
        auto result = project_variant(desc, program.id, values);
        check(result.ok(), "合法投影失败");
        auto& selection = result.value();
        auto& key = selection.key;
        bool color = program.id.name == "color";
        check(key.program == program.id.name && key.features.size() == (color ? 2u : 1u) &&
                  key.features[0] == feature_value{alpha, a} &&
                  (!color || key.features[1] == feature_value{detail_id, d}),
              "程序的逻辑投影错误");
        check(selection.macros.size() == key.features.size() &&
                  selection.macros[0] == shader_macro{"LEAF_ALPHA", a * 7} &&
                  (!color || selection.macros[1] == shader_macro{"LEAF_DETAIL", d}),
              "宏编码错误");
        auto artifact = cache.compile(
            {"leaf.slang", source, stage::fragment, program.id.name, selection.macros}, resolve);
        if (artifact.failed())
          throw std::runtime_error(artifact.error().message);
        bool repeated = std::ranges::find(seen, key) != seen.end();
        check(artifact.value().reused == repeated, "重复投影没有复用实际编译");
        if (repeated)
          continue;
        auto& compiled = artifact.value().build->shader;
        check(compiled.includes.size() == a, "条件依赖不匹配");
        if (color && d)
          check(previous_color != compiled.spirv, "Detail 未改变颜色程序");
        if (!output.empty()) {
          std::ofstream f(output / ("leaf_" + std::to_string(seen.size()) + ".spv"),
                          std::ios::binary);
          f.write(reinterpret_cast<const char*>(compiled.spirv.data()),
                  static_cast<std::streamsize>(compiled.spirv.size() * 4));
          f.close();
          check(f.good(), "写入变体失败");
          std::ofstream web(output / ("leaf_" + std::to_string(seen.size()) + ".wgsl"),
                            std::ios::binary);
          web << compiled.wgsl;
          web.close();
          check(web.good(), "写入 WGSL 变体失败");
        }
        seen.push_back(key);
        if (color)
          previous_color = compiled.spirv;
      }
    }
  }
  check(seen.size() == 8, "三个程序应有 4 + 2 + 2 个变体");
  auto rebuild = [&] {
    unsigned count = 0;
    for (unsigned a : {0u, 1u}) {
      values[1].value = a;
      for (unsigned d : {0u, 1u}) {
        values[0].value = d;
        for (auto& program : programs) {
          auto choice = project_variant(desc, program.id, values).value();
          std::ranges::reverse(choice.macros);
          reads = 0;
          auto built = cache.compile(
              {"leaf.slang", source, stage::fragment, program.id.name, choice.macros}, resolve);
          check(built.ok() && reads == a, "条件依赖漏读或重复读取");
          if (!built.value().reused)
            ++count;
        }
      }
    }
    return count;
  };
  check(rebuild() == 0, "重排宏或重复构建导致重编");
  include += "\n// 修改共享裁剪函数\n";
  check(rebuild() == 4, "共享依赖变化应只影响启用裁剪的四个变体");
  source += "\n// 主文件修订\n";
  check(rebuild() == 8 && rebuild() == 0, "主文件变更未完整失效");
  values[0].value = 0;
  auto baseline = project(0).value();
  auto defaults = project_variant(desc, programs[0].id, {values + 1, 1}).value();
  check(defaults.key == baseline.key && defaults.macros == baseline.macros, "默认值产生了额外变体");
  std::swap(values[0], values[1]);
  std::swap(features[0], features[1]);
  check(project(0).value().key == baseline.key, "重排改变逻辑键");
  std::swap(features[0], features[1]);
  std::swap(values[0], values[1]);
  mask[0].macro_value = 9;
  auto recoded = project(0).value();
  check(recoded.key == baseline.key && recoded.macros != baseline.macros, "编码与逻辑键混淆");
  mask[0].macro_value = 7;
  check(project_variant(desc, programs[1].id, {}).failed(), "缺少必填选择");
  check(project_variant(desc, {"missing", "unknown"}, values).failed(), "未知程序");
  values[0].source = geometry;
  check(project(1).failed() && project(1).error().location == "detail", "错误来源被投影丢弃");
  values[0].source = material;
  values[0].value = 3;
  check(project(1).failed(), "越界输入被投影丢弃");
  values[0] = values[1];
  check(project(0).failed(), "重复供值");
  values[0].guid = {};
  check(project(0).failed(), "未知维度");
  features[0].source = feature_source::unknown;
  check(validate_definition(desc).failed(), "未声明供值来源");
  features[0].source = material;
  detail_values[1].value = 0;
  check(validate_definition(desc).failed(), "同一逻辑值存在两种宏编码");
  detail_values[1].value = 1;
  features[0].default_value = 4;
  check(validate_definition(desc).failed(), "非法默认值");
  features[0].default_value = 0;
  features[0].guid = alpha;
  check(validate_definition(desc).failed(), "重复维度身份");
  features[0].guid = detail_id;
  features[0].macro = "LEAF_ALPHA";
  check(validate_definition(desc).failed(), "宏冲突");
  features[0].macro = "LEAF_DETAIL";
  programs[0].offline_features = {};
  auto empty = project_variant(desc, programs[0].id, {});
  check(empty.ok() && empty.value().key.features.empty() && empty.value().macros.empty(),
        "已确认不消费任何维度的程序仍要求供值");
  programs[0].offline_features = both;
  programs[0].scope = feature_scope::unknown;
  check(validate_definition(desc).failed(), "未确认的消费范围");
  programs[0].scope = feature_scope::exact;
  shader_macro macros[] = {{"TEST", 0}, {"TEST", 0}};
  compile_input invalid{"test.slang", "float4 main():SV_Target0{return 0;}", stage::fragment,
                        "main", macros};
  check(compile_slang(invalid).failed(), "重复宏");
  macros[1].name = "x -E other";
  check(compile_slang(invalid).failed(), "非法宏名");
  check(validate_definition(desc).ok(), "合法定义失败");
  symbol missing[] = {{"unknown", "line 8"}};
  auto reject = [&] {
    auto r = validate_definition(desc);
    check(r.failed() && r.error().location == "line 8", "错误引用缺失位置");
  };
  passes[0].properties = missing;
  reject();
  passes[0].properties = properties;
  programs[0].offline_features = missing;
  reject();
  programs[0].offline_features = both;
  passes[0].program = missing[0];
  reject();
  passes[0].program = programs[0].id;
  passes[0].state = missing[0];
  reject();
  passes[0].state = states[0];
  symbol duplicate[] = {properties[0], {"tint", "line 8"}};
  desc.properties = duplicate;
  reject();
}
}
int main(int argc, char** argv) try {
  if (argc == 3 && std::string_view(argv[1]) == "--compare") {
    compare(argv[2]);
    return 0;
  }
  check(argc == 3 || argc == 4, "需要输入目录、标准着色器根目录及可选的输出目录");
  fs::path root = argv[1];
  slang_contract();
  cache_contract();
  definitions(root, argc == 4 ? fs::path(argv[3]) : fs::path{});
  check(compile_slang({"-help", "void main() {}", stage::compute}).failed(), "文件名被解释为选项");
  auto broken = compile_slang({"broken.slang", "float4 main( {", stage::vertex});
  check(broken.failed() && broken.error().message.find("broken.slang") != std::string::npos,
        "缺少源位置");
  auto source = read(root / "triangle.slang");
  auto missing = compile_slang({"triangle.slang", source, stage::vertex});
  check(missing.failed() && missing.error().message.find("color.slangh") != std::string::npos,
        "未报告缺失依赖");
  fs::path headers = argv[2];
  int calls = 0;
  auto resolve = [&](std::string_view name) -> std::optional<std::string> {
    ++calls;

    if (name == "granit/standard/slang/environment.slangh" ||
        name == "granit/standard/slang/shadow_filter.slangh" ||
        name == "granit/standard/slang/ibl.slangh" ||
        name == "granit/standard/slang/surface.slangh" ||
        name == "granit/standard/slang/lighting.slangh" ||
        name == "granit/standard/slang/pbr.slangh")
      return read(headers / name);
    if (name == "granit/standard/slang/cast.slang")
      return read(headers / name);
    if (name != "color.slangh" && name != "mask.slangh")
      return {};
    return read(root / name);
  };
  for (auto [name, target] : {std::pair{"triangle", stage::vertex},
                              {"distant", stage::vertex},
                              {"sample", stage::fragment},
                              {"sample_moved", stage::fragment},
                              {"mask_color", stage::fragment},
                              {"mask_depth", stage::fragment},
                              {"mask_shadow", stage::fragment},
                              {"mask_probe", stage::fragment},
                              {"unlit", stage::fragment},
                              {"mesh", stage::vertex},
                              {"forward", stage::fragment},
                              {"pick_vertex", stage::vertex},
                              {"canvas_world", stage::vertex},
                              {"canvas_vertex", stage::vertex},
                              {"canvas_solid", stage::fragment},
                              {"canvas_image", stage::fragment},
                              {"fullscreen", stage::vertex},
                              {"fxaa", stage::fragment},
                              {"encode_srgb", stage::fragment},
                              {"filmic", stage::fragment},
                              {"forward_blend", stage::fragment},
                              {"shadowed_blend", stage::fragment},
                              {"ibl_blend", stage::fragment},
                              {"shadow_ibl_blend", stage::fragment},
                              {"cast", stage::fragment},
                              {"sky_vertex", stage::vertex},
                              {"sky", stage::fragment},
                              {"ibl", stage::fragment},
                              {"shadow_ibl", stage::fragment},
                              {"shadowed", stage::fragment},
                              {"lit", stage::fragment},
                              {"custom", stage::fragment},
                              {"empty", stage::compute},
                              {"strides", stage::compute},
                              {"unsupported", stage::compute},
                              {"dynamic", stage::compute}}) {
    auto file = std::string(name) + ".slang";
    auto text = read(
        file == "pick_vertex.slang" || file.starts_with("canvas_") || file == "fxaa.slang" ||
                file == "encode_srgb.slang" || file == "filmic.slang" ||
                file == "fullscreen.slang" || file.ends_with("_blend.slang") ||
                file == "sky_vertex.slang" || file == "sky.slang" || file == "ibl.slang" ||
                file == "shadow_ibl.slang" || file == "cast.slang" || file == "shadowed.slang" ||
                file == "mesh.slang" || file == "forward.slang" || file == "unlit.slang"
            ? headers / "granit/standard/slang" / file
            : root / file);
    auto result = compile_slang({file, text, target}, resolve);
    if (result.failed())
      throw std::runtime_error(result.error().message);
    auto& output = result.value();
    if (file.ends_with("_blend.slang"))
      file.erase(file.size() - 12, 6);
    check(output.includes.size() ==
              (file == "pick_vertex.slang" || file.starts_with("canvas_") ||
                       file == "sky_vertex.slang" || file == "fullscreen.slang"
                   ? 0u
               : file == "mask_shadow.slang"                              ? 2u
               : file == "mask_color.slang" || file == "mask_depth.slang" ? 1u
               : file == "sky.slang"                                      ? 1u
               : file == "shadow_ibl.slang"                               ? 6u
               : file == "ibl.slang"                                      ? 5u
               : file == "shadowed.slang"
                   ? 4u
                   : (file == "lit.slang" || file == "forward.slang"
                          ? 3u
                          : ((target == stage::vertex && file != "mesh.slang") ||
                                     file == "unlit.slang" || file == "custom.slang"
                                 ? 1u
                                 : 0u))),
          "依赖数量错误");
    if (argc == 4) {
      std::ofstream f(fs::path(argv[3]) / (std::string(name) + ".spv"), std::ios::binary);
      f.write(reinterpret_cast<const char*>(output.spirv.data()),
              static_cast<std::streamsize>(output.spirv.size() * 4));
      f.close();
      check(f.good(), "写入失败");
      std::ofstream web(fs::path(argv[3]) / (std::string(name) + ".wgsl"), std::ios::binary);
      web << output.wgsl;
      web.close();
      check(web.good(), "写入 WGSL 失败");
    }
  }
  check(calls == 48, "重复查询或访问未启用的依赖");
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
