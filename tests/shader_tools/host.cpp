// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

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
      throw std::runtime_error(a.error().message);
    if (b.failed())
      throw std::runtime_error(b.error().message);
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
void definitions() {
  symbol properties[] = {{"tint", "P1"}}, variants[] = {{"lit", "V1"}},
         states[] = {{"opaque", "S1"}};
  pass_definition passes[] = {{{"base", "pass"}, states[0], properties, variants}};
  definition desc{properties, variants, states, passes};
  check(validate_definition(desc).ok(), "合法定义失败");
  symbol missing[] = {{"unknown", "line 8"}};
  auto reject = [&] {
    auto r = validate_definition(desc);
    check(r.failed() && r.error().location == "line 8", "错误引用缺失位置");
  };
  passes[0].properties = missing;
  reject();
  passes[0].properties = properties;
  passes[0].variants = missing;
  reject();
  passes[0].variants = variants;
  passes[0].state = missing[0];
  reject();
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
  definitions();
  fs::path root = argv[1];
  check(compile_hlsl({"-help", "void main() {}", stage::compute}).failed(), "文件名被解释为选项");
  auto broken = compile_hlsl({"broken.hlsl", "float4 main( {", stage::vertex});
  check(broken.failed() && broken.error().message.find("broken.hlsl") != std::string::npos,
        "缺少源位置");
  auto source = read(root / "triangle.hlsl");
  auto missing = compile_hlsl({"triangle.hlsl", source, stage::vertex});
  check(missing.failed() && missing.error().message.find("color.hlsli") != std::string::npos,
        "未报告缺失依赖");
  fs::path headers = argv[2];
  int calls = 0;
  auto resolve = [&](std::string_view name) -> std::optional<std::string> {
    ++calls;

    if (name == "granit/standard/hlsl/environment.hlsli" ||
        name == "granit/standard/hlsl/shadow_filter.hlsli" ||
        name == "granit/standard/hlsl/ibl.hlsli" || name == "granit/standard/hlsl/surface.hlsli" ||
        name == "granit/standard/hlsl/lighting.hlsli" || name == "granit/standard/hlsl/pbr.hlsli")
      return read(headers / name);
    if (name == "granit/standard/hlsl/cast.hlsl")
      return read(headers / name);
    if (name != "color.hlsli" && name != "mask.hlsli")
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
    auto file = std::string(name) + ".hlsl";
    auto text =
        read(file == "pick_vertex.hlsl" || file.starts_with("canvas_") || file == "fxaa.hlsl" ||
                     file == "encode_srgb.hlsl" || file == "filmic.hlsl" ||
                     file == "fullscreen.hlsl" || file.ends_with("_blend.hlsl") ||
                     file == "sky_vertex.hlsl" || file == "sky.hlsl" || file == "ibl.hlsl" ||
                     file == "shadow_ibl.hlsl" || file == "cast.hlsl" || file == "shadowed.hlsl" ||
                     file == "mesh.hlsl" || file == "forward.hlsl" || file == "unlit.hlsl"
                 ? headers / "granit/standard/hlsl" / file
                 : root / file);
    auto result = compile_hlsl({file, text, target}, resolve);
    if (result.failed())
      throw std::runtime_error(result.error().message);
    auto& output = result.value();
    if (file.ends_with("_blend.hlsl"))
      file.erase(file.size() - 11, 6);
    check(output.includes.size() ==
              (file == "pick_vertex.hlsl" || file.starts_with("canvas_") ||
                       file == "sky_vertex.hlsl" || file == "fullscreen.hlsl"
                   ? 0u
               : file == "mask_shadow.hlsl"                             ? 2u
               : file == "mask_color.hlsl" || file == "mask_depth.hlsl" ? 1u
               : file == "sky.hlsl"                                     ? 1u
               : file == "shadow_ibl.hlsl"                              ? 6u
               : file == "ibl.hlsl"                                     ? 5u
               : file == "shadowed.hlsl"
                   ? 4u
                   : (file == "lit.hlsl" || file == "forward.hlsl"
                          ? 3u
                          : ((target == stage::vertex && file != "mesh.hlsl") ||
                                     file == "unlit.hlsl" || file == "custom.hlsl"
                                 ? 1u
                                 : 0u))),
          "依赖数量错误");
    if (argc == 4) {
      std::ofstream f(fs::path(argv[3]) / (std::string(name) + ".spv"), std::ios::binary);
      f.write(reinterpret_cast<const char*>(output.spirv.data()),
              static_cast<std::streamsize>(output.spirv.size() * 4));
      f.close();
      check(f.good(), "写入失败");
    }
  }
  check(calls == 48, "重复查询或访问未启用的依赖");
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
