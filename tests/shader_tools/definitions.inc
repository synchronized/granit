// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

void slang_contract() {
  const char* source = R"(
import palette;
struct Block { float4 value; };
[vk::binding(0, 2)] ConstantBuffer<Block> material;
[vk::binding(0, 1)] ConstantBuffer<Block> light;
float4 paint() : SV_Target0 { return shade(material.value * light.value); }
)";
  caors::string module = "public float4 shade(float4 v) { return v; }";
  auto resolve = [&](std::string_view name) -> std::optional<caors::string> {
    if (name == "palette.slang")
      return module;
    return {};
  };
  slang_cache cache(2);
  compile_input input{"shade.slang", source, stage::fragment, "paint"};
  auto result = cache.compile(input, resolve);
  if (result.failed())
    throw std::runtime_error(result.error().message.c_str());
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
  caors::string source = "#include \"parent.slangh\"\n[shader(\"fragment\")] float4 main() : "
                         "SV_Target0 { return shade(); }";
  caors::string parent = "#include \"nested.slangh\"";
  std::optional<caors::string> nested = "float4 shade() { return 1; }";
  unsigned calls = 0;
  auto read_file = [&](std::string_view name) -> std::optional<caors::string> {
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
      cache.compile(input, [](std::string_view) -> std::optional<caors::string> { throw 1; });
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
  input.execution = stage::compute;
  check(build().failed(), "不同阶段错误命中");
  input.execution = stage::fragment;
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
  auto resolve = [&](std::string_view name) -> std::optional<caors::string> {
    if (name == "mask.slangh") {
      ++reads;
      return include;
    }
    return {};
  };
  caors::vector<variant_key> seen;
  caors::vector<std::uint32_t> previous_color;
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
          throw std::runtime_error(artifact.error().message.c_str());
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
