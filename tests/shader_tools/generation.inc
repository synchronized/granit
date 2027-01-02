// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 对实际交付的标准库做回译，避免用第二次编译的代码替代归档中的阶段。
void extract_standard(const fs::path& root) {
  auto file = read(root / "standard.grshlib");
  auto bytes = std::as_bytes(std::span(file));
  auto reader = library_reader::load(bytes).value();
  auto index = inspect_library(bytes).value();
  caors::map<caors::string, std::uint32_t> written;
  for (auto& p : index) {
    for (auto& ref : p.stages) {
      check(!ref.alias.empty() &&
                ref.alias.find_first_not_of(
                    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") ==
                    caors::string::npos,
            "标准阶段别名无效");
      auto name = ref.alias + (p.format == shader_format::spirv ? ".spv" : ".wgsl");
      auto [it, inserted] = written.emplace(name, ref.payload);
      check(it->second == ref.payload, "共享阶段载荷不一致");
      if (!inserted)
        continue;
      auto entry = reader.find({p.shader, p.program, p.format, p.selection}, ref.execution);
      check(entry && entry->reflection.name == "main", "标准入口不匹配");
      if (ref.alias == "sky_vertex") {
        auto& reflection = entry->reflection;
        check(reflection.constants.size() == 1 && reflection.constants.front().default_value == 0 &&
                  reflection.specialize("granit_sky_far", 1).has_value(),
              "天空需要可选的远平面特化，默认兼容先绘制天空的管线");
      }
      if (ref.alias.ends_with("_blend")) {
        auto base = p.program.substr(0, p.program.size() - 6);
        auto solid = reader.find({p.shader, base, p.format, p.selection}, ref.execution);
        check(solid && solid->artifact.data() == entry->artifact.data(),
              "两种 Alpha 模式必须复用同一片元载荷");
        auto& reflection = entry->reflection;
        bool mapped = !p.program.starts_with("mesh_");
        bool ibl = ref.alias.find("ibl") != caors::string::npos;
        check(reflection.constants.size() == (mapped ? 3u : 2u) + 3u * unsigned(ibl) &&
                  reflection.specialize("granit_direct_surface", 1).has_value() == ibl &&
                  reflection.specialize("granit_linear_edge", 128).has_value() == ibl &&
                  reflection.specialize("granit_sun_small_ibl", 1).has_value() == ibl &&
                  std::ranges::all_of(reflection.constants,
                                      [](auto c) { return c.default_value == 0; }) &&
                  reflection.specialize("granit_double_sided", 1).has_value() &&
                  reflection.specialize("granit_mask", 1).has_value() == mapped &&
                  reflection.specialize("granit_blend", 1).has_value(),
              "缺少标准 Alpha 特化常量或默认值错误");
      }
      std::ofstream out(root / name, std::ios::binary);
      out.exceptions(std::ios::badbit | std::ios::failbit);
      out.write(reinterpret_cast<const char*>(entry->code.data()),
                static_cast<std::streamsize>(entry->code.size()));
      out.close();
    }
  }
}

auto read_words(const fs::path& path) {
  auto bytes = read(path);
  check(bytes.size() % 4 == 0, "未对齐的 SPIR-V");
  caors::vector<std::uint32_t> words(bytes.size() / 4);
  std::memcpy(words.data(), bytes.data(), bytes.size());
  return words;
}
using granit_codegen::emit;
void compare(const fs::path& root) {
  for (auto name : {"textured_forward",
                    "depth_cast",
                    "masked_depth_cast",
                    "depth_ibl",
                    "cube_ibl",
                    "depth_ibl_blend",
                    "textured_depth_ibl",
                    "textured_cube_ibl",
                    "textured_depth_ibl_blend",
                    "uv_depth_ibl",
                    "uv_cube_ibl",
                    "uv_depth_ibl_blend",
                    "mapped_depth_ibl",
                    "mapped_cube_ibl",
                    "mapped_depth_ibl_blend",
                    "textured_forward_blend",
                    "textured_ibl",
                    "textured_ibl_blend",
                    "textured_mesh",
                    "textured_shadow_ibl",
                    "textured_shadow_ibl_blend",
                    "textured_shadowed",
                    "textured_shadowed_blend",
                    "uv_ibl",
                    "uv_forward",
                    "uv_forward_blend",
                    "uv_shadowed",
                    "uv_shadowed_blend",
                    "uv_ibl_blend",
                    "uv_shadow_ibl",
                    "uv_shadow_ibl_blend",
                    "mapped_forward",
                    "mapped_forward_blend",
                    "mapped_shadowed",
                    "mapped_shadowed_blend",
                    "mapped_ibl_blend",
                    "mapped_shadow_ibl",
                    "mapped_shadow_ibl_blend",
                    "mapped_mesh",
                    "mapped_ibl",
                    "triangle",
                    "mesh",
                    "forward",
                    "masked_pick_vertex",
                    "masked_pick",
                    "masked_cast",
                    "pick_vertex",
                    "canvas_world",
                    "canvas_vertex",
                    "canvas_image",
                    "canvas_solid",
                    "fullscreen",
                    "fxaa",
                    "encode_srgb",
                    "filmic",
                    "forward_blend",
                    "shadowed_blend",
                    "ibl_blend",
                    "shadow_ibl_blend",
                    "cast",
                    "sky_vertex",
                    "sky",
                    "ibl",
                    "shadow_ibl",
                    "shadowed",
                    "distant",
                    "mirrored_slope",
                    "sample",
                    "sample_moved",
                    "mask_color",
                    "mask_depth",
                    "mask_shadow",
                    "mask_probe",
                    "unlit",
                    "lit",
                    "custom",
                    "empty",
                    "strides",
                    "unsupported",
                    "dynamic",
                    "mixed",
                    "sample_views"}) {
    auto native = read_words(root / (caors::string(name) + ".spv"));
    auto web = read_words(root / (caors::string(name) + ".rt.spv"));
    auto paired = reflect_portable_pair(native, web);
    if (std::string_view(name) == "unsupported") {
      auto b = reflect_portable(web);
      check(paired.failed() && b.failed() && paired.error().location == "main [0][0]" &&
                b.error().location == paired.error().location,
            "缺少 Storage 位置诊断");
      continue;
    }
    if (paired.failed())
      throw std::runtime_error(
          (caors::string(name) + " " + paired.error().location + ": " + paired.error().message)
              .c_str());
    auto& info = paired.value();
    const bool uv = std::string_view(name).starts_with("uv_");
    const bool textured = std::string_view(name).starts_with("textured_");
    if ((uv || textured || std::string_view(name).starts_with("mapped_")) &&
        info.execution == stage::fragment) {
      auto layout = resolve_standard_surface(shader_format::spirv, info);
      check(layout.ok() && layout.value().group_index() == 1 &&
                info.resources.size() >= (textured ? 3u
                                          : uv     ? 9u
                                                   : 11u),
            "标准贴图离线布局不匹配");
    }
    if (std::string_view(name) == "sample_views") {
      namespace gpu = granit::gpu;
      const auto& r = info.resources;
      check(r.size() == 5 && r[0].sampling.dimension == gpu::view_dimension::d2_array &&
                r[1].sampling.dimension == gpu::view_dimension::cube &&
                r[2].sampling.sample_type == gpu::texture_sample_type::depth &&
                r[3].sampling.sampler == gpu::sampler_kind::ordinary &&
                r[4].sampling.sampler == gpu::sampler_kind::comparison,
            "采样接口不匹配");
    }
    if (std::string_view(name) == "mixed") {
      check(info.resources.size() == 3 && info.resources[0].group == 1 &&
                info.resources[0].name == "image" &&
                info.resources[0].kind == binding_kind::texture &&
                info.resources[1].kind == binding_kind::sampler,
            "跨组纹理或采样器错误");
      auto& r = info.resources[2];
      check(r.group == 2 && r.binding == 3 && r.min_size == 80 && r.name == "surface" &&
                r.fields ==
                    caors::vector<field_layout>{{0, 16, 1, 0, "tint", scalar_kind::float32, 4},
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
    bool mapped = id.starts_with("mapped_") && id != "mapped_mesh";
    if (uv)
      id.remove_prefix(3);
    if (mapped)
      id.remove_prefix(7);
    if (textured && id != "textured_mesh")
      id.remove_prefix(9);
    bool comparison = id == "depth_ibl" || id == "cube_ibl";
    bool ibl = comparison || id == "ibl" || id == "shadow_ibl";
    bool shadow = comparison || id == "shadowed" || id == "shadow_ibl";
    bool lit = ibl || shadow || id == "lit" || id == "forward";
    if (id == "canvas_image") {
      caors::vector<resource_layout> expected = {{0, 0, binding_kind::texture, {}},
                                                 {0, 1, binding_kind::sampler, {}}};
      check(info.execution == stage::fragment && info.resources == expected, "画布采样布局不匹配");
    }
    if (id == "pick_vertex" || id == "canvas_world" || id == "canvas_vertex" ||
        id == "canvas_solid")
      check(info.resources.empty() &&
                info.execution == (id != "canvas_solid" ? stage::vertex : stage::fragment),
            "画布接口不匹配");
    if (id == "filmic" || id == "fxaa" || id == "encode_srgb") {
      caors::vector<resource_layout> expected = {
          {0, 0, binding_kind::texture, {}},
          {0, 1, binding_kind::uniform_buffer, {{0, 16, 1, 16}}}};
      check(info.resources == expected && info.execution == stage::fragment, "色调映射布局不匹配");
    }
    if (lit || id == "unlit" || id == "custom" || id == "sky") {
      caors::vector<resource_layout> expected;
      if (lit)
        expected.push_back({0, 1, binding_kind::uniform_buffer, {{0, 1040, 65, 16}}});
      if (shadow) {
        expected.push_back({0, 2, binding_kind::uniform_buffer, {{0, 320, 20, 16}}});
        for (unsigned i = 3; i <= 6; ++i)
          expected.push_back({0, i, binding_kind::texture, {}});
      }
      if (ibl || id == "sky") {
        expected.push_back({0, 7, binding_kind::uniform_buffer, {{0, 96, 6, 16}}});
        expected.push_back({0, 8, binding_kind::texture, {}});
        expected.push_back({0, 9, binding_kind::sampler, {}});
      }
      if (comparison) {
        for (unsigned i = 2; i <= 5; ++i)
          expected[i].sampling.sample_type = granit::gpu::texture_sample_type::depth;
        expected.push_back({0, 10, binding_kind::sampler, {}});
        expected.back().sampling.sampler = granit::gpu::sampler_kind::comparison;
      }
      if (id == "cube_ibl") {
        for (unsigned i : {11u, 12u}) {
          expected.push_back({0, i, binding_kind::texture, {}});
          expected.back().sampling.dimension = granit::gpu::view_dimension::cube;
        }
      }
      if (id != "sky")
        expected.push_back({lit ? 1u : 0u,
                            0,
                            binding_kind::uniform_buffer,
                            {{0, 16, 1, 0}, {16, 16, 1, 0}, {32, 16, 1, 0}}});
      if (uv || mapped || textured)
        for (unsigned offset = 48; offset < 208; offset += 16)
          expected.back().fields.push_back({offset, 16, 1, 0});
      if (uv || mapped || textured)
        for (unsigned i = 1; i <= (textured ? 2u : 10u); ++i) {
          if (uv && (i == 5 || i == 6))
            continue;
          expected.push_back({1, i, i % 2 ? binding_kind::texture : binding_kind::sampler, {}});
        }
      check(info.execution == stage::fragment && info.resources == expected,
            "标准材质的布局不匹配");
      continue;
    }
    if (id.starts_with("mask_")) {
      caors::vector<resource_layout> expected = {
          {0, 0, binding_kind::uniform_buffer, {{0, 16, 1, 0}}}};
      if (id != "mask_probe") {
        expected[0].fields.push_back({16, 16, 1, 0});
        expected.push_back({0, 1, binding_kind::texture, {}});
      }
      if (id == "mask_depth") {
        expected[0].binding = 2;
        expected[1].binding = 3;
      }
      check(info.execution == stage::fragment && info.resources == expected, "裁剪接口不匹配");
      continue;
    }
    if (id == "textured_mesh" || id == "mapped_mesh" || std::string_view(name) == "mesh" ||
        std::string_view(name) == "triangle" || std::string_view(name) == "distant" ||
        std::string_view(name) == "mirrored_slope")
      check(info.execution == stage::vertex && info.resources.empty(), "顶点接口不匹配");
    if (std::string_view(name) == "empty")
      check(info.execution == stage::compute && info.resources.empty() && info.workgroup[0] == 1 &&
                info.workgroup[1] == 1 && info.workgroup[2] == 1,
            "计算接口不匹配");
    if (std::string_view(name) == "strides") {
      caors::vector<resource_layout> expected = {
          {0, 0, binding_kind::storage_buffer, {{0, 4, 0, 4}}},
          {0, 1, binding_kind::storage_buffer, {{0, 8, 0, 8}}}};
      check(info.resources == expected, "标量或二分量向量步长不匹配");
    }
    if (std::string_view(name) == "dynamic") {
      caors::vector<resource_layout> expected = {
          {0, 0, binding_kind::storage_buffer, {{0, 16, 0, 16}}}};
      check(info.execution == stage::compute && info.workgroup[0] == 8 && info.workgroup[1] == 1 &&
                info.workgroup[2] == 1 && info.resources == expected,
            "运行时数组接口不匹配");
    }
    if (id == "sample_moved") {
      caors::vector<resource_layout> expected = {
          {0, 0, binding_kind::uniform_buffer, {{0, 16, 1, 16}}},
          {0, 3, binding_kind::texture, {}},
          {0, 4, binding_kind::texture, {}},
          {0, 5, binding_kind::sampler, {}}};
      check(info.execution == stage::fragment && info.resources == expected, "迁移采样布局不匹配");
    }
    if (std::string_view(name) == "sample") {
      check(info.execution == stage::fragment, "片元阶段不匹配");
      caors::vector<resource_layout> expected = {
          {0, 0, binding_kind::uniform_buffer, {{0, 16, 1, 16}}},
          {0, 1, binding_kind::texture, {}},
          {0, 2, binding_kind::sampler, {}}};
      check(info.resources == expected, "颜色、纹理或采样器不匹配");
    }
  }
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
    caors::string source = "struct Object { " + caors::string(type) + R"( data; };
[vk::binding(0, 3)] StructuredBuffer<Object> objects;
float4 main() : SV_Position { return float4(objects[0].data); }
)";
    auto result = compile_slang({"objects.slang", source, stage::vertex});
    if (result.failed())
      throw std::runtime_error(result.error().message.c_str());
    return reflect_portable(result.value().spirv);
  };
  auto valid = table("float4");
  check(valid.ok() && valid.value().resources.size() == 1 &&
            valid.value().resources[0].kind == binding_kind::read_only_storage &&
            valid.value().resources[0].min_size == 16 &&
            valid.value().resources[0].name == "objects",
        "顶点对象表反射错误");
  auto invalid = table("uint4");
  check(invalid.failed() && invalid.error().location == "main [3][0]", "误接收非浮点对象表");
}

// 交付真实绘制组合。单入口回译比较与不支持的布局仍独立验证。
void emit_bytes(std::ostream& out, const caors::string& id, const auto& bytes) {
  out << "inline constexpr unsigned char " << id << "[] = {";
  for (std::size_t i = 0; i < bytes.size(); ++i)
    out << (i % 24 ? " " : "\n") << std::to_integer<unsigned>(bytes[i]) << ",";
  out << "};\n";
}

void build_fixtures(const fs::path& root, const fs::path& headers, validation_tools tools,
                    const fs::path& output) {
  struct fixture {
    std::string_view program, vertex, fragment, compute;
  };
  constexpr fixture cases[] = {{"sample", "triangle", "sample", {}},
                               {"sample_moved", "triangle", "sample_moved", {}},
                               {"sample_views", "fullscreen", "sample_views", {}},
                               {"distant", "distant", "sample", {}},
                               {"mirrored_slope", "mirrored_slope", "sample", {}},
                               {"lit", "triangle", "lit", {}},
                               {"custom", "triangle", "custom", {}},
                               {"mask_color", "fullscreen", "mask_color", {}},
                               {"mask_depth", "fullscreen", "mask_depth", {}},
                               {"mask_shadow", "fullscreen", "mask_shadow", {}},
                               {"mask_probe", "fullscreen", "mask_probe", {}},
                               {"empty", {}, {}, "empty"},
                               {"dynamic", {}, {}, "dynamic"},
                               {"fixed", {}, {}, "fixed"}};
  auto source = [&](std::string_view key) -> build_result<std::optional<caors::string>> {
    auto path = key == "fullscreen.slang" ? headers / "granit/standard/slang/fullscreen.slang"
                                          : (key.starts_with("granit/") ? headers : root) / key;
    if (!fs::is_regular_file(path))
      return std::optional<caors::string>{};
    return std::optional{read(path)};
  };
  auto require = [](auto result) {
    if (result.failed())
      throw std::runtime_error(
          (result.error().detail.location + " " + result.error().detail.message).c_str());
    return std::move(result.value());
  };
  auto session = require(build_session::open({{}, source}, tools));
  target_profile profiles[] = {{shader_format::spirv, "portable"},
                               {shader_format::wgsl, "portable"}};
  program_cache cache(0);
  caors::vector<std::shared_ptr<const program_artifact>> programs;
  programs.reserve(std::size(cases));
  caors::vector<library_input> inputs;
  for (const auto& c : cases) {
    auto first = caors::string(c.compute.empty() ? c.vertex : c.compute) + ".slang";
    auto second = caors::string(c.fragment) + ".slang";
    std::string_view roots[] = {first, second};
    entry_request entries[] = {{first, "main", c.compute.empty() ? stage::vertex : stage::compute},
                               {second, "main", stage::fragment}};
    auto n = c.compute.empty() ? 2u : 1u;
    analysis_case analysis[] = {{"fixture", {}, {entries, n}}};
    auto catalog = require(session.analyze({roots, n}, analysis));
    auto points = catalog.entries();
    program_selection selected[] = {{caors::string(c.program), {points.begin(), points.end()}}};
    program_definition rules[] = {{{c.program, c.program}, {}, feature_scope::exact}};
    auto shader = require(session.resolve(
        catalog,
        {import_kind::initial, pairing_source::settings, selected, {}, {{}, {}, {}, {}, rules}}));
    batch_request requests[] = {{{c.program, {}, profiles}}};
    auto items = require(cache.compile_batch(session, shader, requests));
    if (items.front().error)
      throw std::runtime_error(items.front().error->detail.message.c_str());
    programs.push_back(items.front().artifact);
    if (c.program == "sample_views") {
      std::ofstream single(output.parent_path() / "sampling.h");
      single.exceptions(std::ios::badbit | std::ios::failbit);
      single << "namespace single_sampling {";
      library_input input[] = {{"test", *programs.back()}};
      for (auto target : {shader_format::spirv, shader_format::wgsl}) {
        auto subset = build_library(input, {&target, 1}).value();
        emit_bytes(single, target == shader_format::spirv ? "native" : "web",
                   encode_library(subset).value());
      }
      single << "}";
      single.close();
    }
    inputs.push_back({"test", *programs.back(), c.vertex, c.fragment, c.compute});
  }
  shader_format formats[] = {shader_format::spirv, shader_format::wgsl};
  auto archive = build_library(inputs, formats);
  if (archive.failed())
    throw std::runtime_error(archive.error().message.c_str());
  auto file = encode_library(archive.value()).value();
  // 对照运行时测试实际消费的所有阶段，包含矩阵、采样布局与计算入口。
  auto reader = library_reader::load(file);
  check(reader.ok(), "离线读取回归库失败");
  for (const auto& input : inputs) {
    auto key = selection_key(input.artifact).value();
    for (const auto& target : input.artifact.targets) {
      for (const auto& entry : target.entries) {
        const auto& layout = entry.paired_layout ? *entry.paired_layout : entry.layout;
        auto found = reader.value().find(
            {input.shader, input.artifact.key.program, target.profile.format, key},
            layout.execution);
        check(found && found->reflection.name == entry.emitted_name &&
                  found->reflection.bindings.size() == layout.resources.size() &&
                  found->reflection.constants.size() == entry.constants.size(),
              "阶段反射与编译结果不一致");
        std::size_t i = 0, j = 0;
        for (const auto& resource : layout.resources) {
          const auto& binding = found->reflection.bindings[i++];
          check(binding.group == resource.group && binding.binding == resource.binding &&
                    binding.kind == resource.kind && binding.sampling == resource.sampling &&
                    binding.min_size == resource.min_size,
                "资源绑定不匹配");
          for (const auto& field : resource.fields) {
            check(j < found->reflection.members.size(), "缺少反射成员");
            const auto& member = found->reflection.members[j++];
            check(member.name == field.name && member.offset == field.offset &&
                      member.size == field.element_size() && member.count == field.count &&
                      member.stride == field.stride && member.matrix == field.matrix &&
                      member.scalar == field.scalar && member.lanes == field.lanes,
                  "成员布局不匹配");
          }
        }
        check(j == found->reflection.members.size(), "多余反射成员");
      }
    }
  }
  std::ofstream out(output, std::ios::binary);
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
  out.close();
}
