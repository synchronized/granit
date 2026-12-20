// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

std::string read(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input.good())
    throw std::runtime_error("无法读取测试输入 " + path.string());
  return {std::istreambuf_iterator<char>(input), {}};
}
auto read_words(const fs::path& path) {
  auto bytes = read(path);
  check(bytes.size() % 4 == 0, "未对齐的 SPIR-V");
  std::vector<std::uint32_t> words(bytes.size() / 4);
  std::memcpy(words.data(), bytes.data(), bytes.size());
  return words;
}
using granit_codegen::emit;
void compare(const fs::path& root) {
  std::ofstream out(root / "interfaces.h");
  out.exceptions(std::ios::badbit | std::ios::failbit);
  for (auto name : {"triangle",      "mesh",           "forward",      "pick_vertex",
                    "canvas_world",  "canvas_vertex",  "canvas_image", "canvas_solid",
                    "fullscreen",    "fxaa",           "encode_srgb",  "filmic",
                    "forward_blend", "shadowed_blend", "ibl_blend",    "shadow_ibl_blend",
                    "cast",          "sky_vertex",     "sky",          "ibl",
                    "shadow_ibl",    "shadowed",       "distant",      "sample",
                    "sample_moved",  "mask_color",     "mask_depth",   "mask_shadow",
                    "mask_probe",    "unlit",          "lit",          "custom",
                    "empty",         "strides",        "unsupported",  "dynamic",
                    "mixed"}) {
    auto native = read_words(root / (std::string(name) + ".spv"));
    auto web = read_words(root / (std::string(name) + ".rt.spv"));
    auto paired = reflect_portable_pair(native, web);
    if (std::string_view(name) == "unsupported") {
      auto b = reflect_portable(web);
      check(paired.failed() && b.failed() && paired.error().location == "main [0][0]" &&
                b.error().location == paired.error().location,
            "缺少 Storage 位置诊断");
      continue;
    }
    if (paired.failed())
      throw std::runtime_error(std::string(name) + " " + paired.error().location + ": " +
                               paired.error().message);
    auto& info = paired.value();
    if (std::string_view(name) == "mixed") {
      check(info.resources.size() == 3 && info.resources[0].group == 1 &&
                info.resources[0].name == "image" &&
                info.resources[0].kind == resource_kind::texture_2d &&
                info.resources[1].kind == resource_kind::sampler,
            "跨组纹理或采样器错误");
      auto& r = info.resources[2];
      check(r.group == 2 && r.binding == 3 && r.min_size == 80 && r.name == "surface" &&
                r.fields ==
                    std::vector<field_layout>{{0, 16, 1, 0, "tint", scalar_kind::float32, 4},
                                              {16, 4, 1, 0, "roughness", scalar_kind::float32, 1},
                                              {20, 4, 1, 0, "mode", scalar_kind::int32, 1},
                                              {24, 8, 1, 0, "flags", scalar_kind::uint32, 2},
                                              {32, 32, 2, 16, "layers", scalar_kind::float32, 4},
                                              {64, 4, 1, 0, "metallic", scalar_kind::float32, 1}},
            "混合材质字段布局错误");
      check(r.fields[1].alignment() == 4 && r.fields[3].alignment() == 8 &&
                r.fields[4].element_size() == 16 && r.fields[4].alignment() == 16,
            "元素对齐错误");
      continue;
    }
    if (std::string_view(name) != "strides")
      emit(out, name, info);
    check(info.entry == "main", "入口不匹配");
    // 下列固定用例独立核对绑定和字节范围，不依赖编译器生成的调试名称。
    for (auto& resource : info.resources) {
      resource.name.clear();
      resource.min_size = 0;
      for (auto& f : resource.fields)
        f = {f.offset, f.size, f.count, f.stride};
    }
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
      continue;
    }
    if (id.starts_with("mask_")) {
      std::vector<resource_layout> expected = {{0, 0, resource_kind::uniform, {{0, 16, 1, 0}}}};
      if (id != "mask_probe") {
        expected[0].fields.push_back({16, 16, 1, 0});
        expected.push_back({0, 1, resource_kind::texture_2d, {}});
      }
      if (id == "mask_depth") {
        expected[0].binding = 2;
        expected[1].binding = 3;
      }
      check(info.target == stage::fragment && info.resources == expected, "裁剪接口不匹配");
      continue;
    }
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
  out.close();
  auto mismatch = reflect_portable_pair(read_words(root / "sample.spv"),
                                        read_words(root / "sample_moved.rt.spv"));
  check(mismatch.failed(), "未拒绝不同目标的绑定差异");
  auto wrong =
      reflect_portable_pair(read_words(root / "unlit.spv"), read_words(root / "mask_probe.rt.spv"));
  check(wrong.failed() && wrong.error().location == "main [0][0]", "同槽异长字段没有定位到绑定");
  auto wrong_stage =
      reflect_portable_pair(read_words(root / "triangle.spv"), read_words(root / "cast.rt.spv"));
  check(wrong_stage.failed(), "未拒绝异阶段入口");
}
void object_table_contract() {
  auto table = [](std::string_view type) {
    std::string source = "struct Object { " + std::string(type) + R"( data; };
[vk::binding(0, 3)] StructuredBuffer<Object> objects;
float4 main() : SV_Position { return float4(objects[0].data); }
)";
    auto result = compile_slang({"objects.slang", source, stage::vertex});
    if (result.failed())
      throw std::runtime_error(result.error().message);
    return reflect_portable(result.value().spirv);
  };
  auto valid = table("float4");
  check(valid.ok() && valid.value().resources.size() == 1 &&
            valid.value().resources[0].kind == resource_kind::read_only_storage &&
            valid.value().resources[0].min_size == 16 &&
            valid.value().resources[0].name == "objects",
        "顶点对象表反射错误");
  auto invalid = table("uint4");
  check(invalid.failed() && invalid.error().location == "main [3][0]", "误接收非浮点对象表");
}
