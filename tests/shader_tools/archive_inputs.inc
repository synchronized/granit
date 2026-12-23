// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

// 两个程序共用顶点。一个程序按 Feature 和泛型实参分别生成四个不同片元。
void archive_inputs(const validation_tools& tools) {
  auto read_source = [](std::string_view path) -> build_result<std::optional<caors::string>> {
    if (path != "one.slang")
      return std::optional<caors::string>{};
    return std::optional<caors::string>{R"(
struct Out { float4 position : SV_Position; float2 uv : TEXCOORD0; };
[shader("vertex")] Out vs(uint i : SV_VertexID) {
  Out o; o.position = float4(i,0,0,1); o.uv = float2(i,1); return o;
}
[shader("fragment")] float4 surface<let N:int>(float2 uv : TEXCOORD0) : SV_Target {
#ifdef DETAIL
  return float4(uv,N,DETAIL);
#else
  return float4(uv,N,0);
#endif
}
[shader("fragment")] float4 pick(float2 uv : TEXCOORD0) : SV_Target {
  return float4(uv,0,1);
}
)"};
  };
  auto require = [](auto result) {
    if (result.failed())
      throw std::runtime_error((result.error().detail.message).c_str());
    return std::move(result.value());
  };
  auto session = require(build_session::open({{}, read_source}, tools));
  std::string_view roots[] = {"one.slang"};
  auto catalog = require(session.analyze(roots));
  auto entry = [&](std::string_view name) {
    auto entries = catalog.entries();
    auto found = std::ranges::find(entries, name, &entry_ref::function);
    check(found != entries.end(), "缺少测试入口");
    return *found;
  };
  program_selection pairs[] = {{"surface", {entry("vs"), entry("surface")}},
                               {"pick", {entry("vs"), entry("pick")}}};
  constexpr auto guid = caors::guid::from_bytes({3});
  feature_encoding domain[] = {{0, 0}, {1, 1}};
  feature_definition feature{
      {"detail", "feature"}, guid, feature_source::material, "DETAIL", domain, 0};
  program_definition rules[] = {{{"surface", "surface"}, {&feature.id, 1}, feature_scope::exact},
                                {{"pick", "pick"}, {}, feature_scope::exact}};
  auto shader = require(session.resolve(catalog, {import_kind::initial,
                                                  pairing_source::settings,
                                                  pairs,
                                                  {},
                                                  {{}, {&feature, 1}, {}, {}, rules}}));
  target_profile both[] = {{shader_format::spirv, "portable"}, {shader_format::wgsl, "portable"}};
  auto build = [&](program_request request) {
    return require(session.compile(require(session.plan(shader, request))));
  };
  auto encode = [](const entry_artifact& stage_entry) {
    auto bytes = encode_stage(stage_entry);
    if (bytes.failed())
      throw std::runtime_error(bytes.error().message.c_str());
    return std::move(bytes.value());
  };
  feature_input candidates[] = {{guid, feature_source::material, 0, "low"},
                                {guid, feature_source::material, 1, "high"},
                                {guid, feature_source::material, 0, "again"}};
  std::span<const feature_input> axes[] = {candidates};
  generic_argument arg[] = {0};
  entry_specialization special[] = {{stage::fragment, arg}};
  batch_request range[] = {{{"surface", {}, both, special}, axes}};
  program_cache batch_cache(0);
  check(batch_cache.compile_batch(session, shader, range, {2}).failed(), "候选域超限");
  auto expanded = require(batch_cache.compile_batch(session, shader, range));
  check(expanded.size() == 3 && expanded[0].artifact && expanded[1].artifact &&
            expanded[2].artifact == expanded[0].artifact && expanded[2].ordinal == 2 &&
            expanded[2].status == batch_status::duplicate,
        "候选域展开或去重失败");
  auto pick = build({"pick", {}, both});
  caors::map<shader_format, caors::vector<std::byte>> vertices;
  for (const auto& target : pick.targets)
    vertices.emplace(target.profile.format, encode(target.entries.at(0)));
  check(vertices.size() == 2, "缺少共享顶点目标");
  caors::map<shader_format, caors::vector<caors::vector<std::byte>>> fragments;
  caors::vector<program_artifact> variants;
  for (unsigned value : {0u, 1u}) {
    feature_input input[] = {{guid, feature_source::material, value, "test"}};
    for (int n : {0, 1}) {
      generic_argument args[] = {n};
      entry_specialization spec[] = {{stage::fragment, args}};
      auto result = build({"surface", input, both, spec});
      if (n == 0)
        check(result.fingerprint == expanded[value].artifact->fingerprint, "逐项和批量编译不一致");
      check(result.key.program == "surface" && result.key.features.size() == 1 &&
                result.key.features[0] == feature_value{guid, value},
            "制品变体投影错误");
      for (const auto& target : result.targets) {
        auto format = target.profile.format;
        check(encode(target.entries.at(0)) == vertices.at(format), "共享顶点制品变化");
        const auto& fs_entry = target.entries.at(1);
        check(std::ranges::equal(fs_entry.arguments(), args), "变体实参不匹配");
        auto bytes = encode(fs_entry);
        auto& seen = fragments[format];
        check(std::ranges::find(seen, bytes) == seen.end(), "不同片元变体意外合并");
        seen.push_back(std::move(bytes));
      }
      variants.push_back(std::move(result));
    }
  }
  caors::vector<library_input> inputs{{"one", pick, "vs", "pick"}};
  for (const auto& v : variants)
    inputs.push_back({"one", v, "vs"});
  shader_format formats[] = {shader_format::spirv, shader_format::wgsl};
  auto full = build_library(inputs, formats);
  check(full.ok() && full.value().payloads.size() == 12, "共享顶点去重");
  auto file = encode_library(full.value());
  check(file.ok(), "双目标库编码");
  auto index = inspect_library(file.value());
  check(index.ok() && index.value().size() == 10, "索引记录缺失");
  auto loaded = library_reader::load(file.value());
  check(loaded.ok(), "离线加载失败");
  auto reader = loaded.value();
  loaded.value() = {};
  auto vertex = reader.find({"one", "pick", formats[0]}, stage::vertex);
  check(vertex && !vertex->code.empty() && vertex->reflection.stage == stage::vertex &&
            !reader.find({"one", "pick", formats[0]}, stage::compute) &&
            !reader.find({"one", "surface", formats[0]}, stage::fragment) &&
            !reader.find({"two", "pick", formats[0]}, stage::vertex) &&
            !reader.find({"one", "pick", shader_format::invalid}, stage::vertex),
        "缺失阶段、选择键、名称或格式发生回退");
  for (const auto& v : variants) {
    auto key = selection_key(v);
    check(key.ok() && !key.value().empty() &&
              std::ranges::count(index.value(), key.value(), &library_program_info::selection) == 2,
          "变体键冲突");
    for (const auto& t : v.targets) {
      granit::gpu::shader_program_key query{"one", "surface", t.profile.format, key.value()};
      for (const auto& e : t.entries) {
        auto found = reader.find(query, e.source.execution);
        check(found && found->reflection.name == e.emitted_name &&
                  std::ranges::equal(found->artifact, encode(e)),
              "离线选择了错误阶段");
        if (e.source.execution == stage::vertex && query.format == formats[0])
          check(found->artifact.data() == vertex->artifact.data(), "共享阶段被重复存储");
      }
    }
  }
  std::reverse(formats, formats + 2);
  std::reverse(variants.begin(), variants.end());
  auto reversed = build_library(inputs, formats);
  check(reversed.ok() && encode_library(reversed.value()).value() == file.value(),
        "构建顺序影响库内容");
  library_input separate[] = {{"one", pick, "vs", "pick"}, {"two", pick, "vs", "pick"}};
  auto shared = build_library(separate, formats);
  check(shared.ok() && shared.value().payloads.size() == 4,
        "不同 Shader 的同名程序应保留且复用阶段");
  auto shared_file = encode_library(shared.value());
  check(shared_file.ok(), "跨 Shader 编码");
  auto shared_index = inspect_library(shared_file.value());
  check(shared_index.ok() && shared_index.value().size() == 4 &&
            shared_index.value().front().shader == "one" &&
            shared_index.value().back().shader == "two",
        "跨 Shader 名称丢失");
  check(build_library({}, formats).failed() && build_library(inputs, {}).failed(), "接受空库");
  shader_format repeated[] = {shader_format::wgsl, shader_format::wgsl};
  check(build_library(inputs, repeated).failed(), "接受重复目标");
  shader_format unknown[] = {shader_format::invalid};
  check(build_library(inputs, unknown).failed(), "接受未知打包目标");
  auto invalid = pick;
  invalid.targets.front().profile.format = shader_format::invalid;
  check(selection_key(invalid).failed(), "选择键接受未知制品目标");
  invalid = pick;
  invalid.targets.back().profile = invalid.targets.front().profile;
  check(selection_key(invalid).failed(), "选择键接受重复制品目标");
  // 用合法编码和摘要隔离反射校验。任一目标重复绑定都应拒绝整库。
  invalid = pick;
  auto& bad_entry = invalid.targets.back().entries.front();
  auto& layout = bad_entry.paired_layout ? *bad_entry.paired_layout : bad_entry.layout;
  layout.resources = {{0, 0, binding_kind::texture, {}}, {0, 0, binding_kind::sampler, {}}};
  library_input malformed[]{{"one", invalid}};
  auto bad_file = encode_library(build_library(malformed, formats).value()).value();
  check(inspect_library(bad_file).ok() && library_reader::load(bad_file).failed(),
        "接受摘要正确但反射无效的归档");
  inputs.push_back(inputs.front());
  check(build_library(inputs, formats).failed(), "接受重复记录");
  inputs.pop_back();
  inputs.back().fragment = "pick";
  check(build_library(inputs, formats).failed(), "接受冲突别名");
  inputs.back().fragment = {};
  full.value().payloads[0][0] ^= std::byte{1};
  check(encode_library(full.value()).failed(), "接受损坏载荷");
  file.value().back() ^= std::byte{1};
  check(library_reader::load(file.value()).failed(), "接受错误摘要");
  file.value().pop_back();
  check(library_reader::load(file.value()).failed(), "接受截断文件");
  check(inspect_library(file.value()).failed(), "接受截断文件");
  file.value() = {};
  check(std::ranges::equal(vertex->artifact, vertices.at(shader_format::spirv)),
        "输入销毁后阶段失效");
  for (const auto& profile : both) {
    check(fragments.at(profile.format).size() == 4, "变体缺失");
    auto trimmed = build_library(inputs, {&profile.format, 1});
    check(trimmed.ok() && trimmed.value().payloads.size() == 6, "单目标库去重");
    for (const auto& b : trimmed.value().payloads)
      check(b[8] == (profile.format == shader_format::spirv ? std::byte{1} : std::byte{2}),
            "夹带其他目标");
    auto single_reader = library_reader::load(encode_library(trimmed.value()).value());
    auto other = profile.format == formats[0] ? formats[1] : formats[0];
    check(single_reader.ok() &&
              single_reader.value().find({"one", "pick", profile.format}, stage::fragment) &&
              !single_reader.value().find({"one", "pick", other}, stage::fragment),
          "单目标查询隐式回退");
    auto single = build({"pick", {}, {&profile, 1}});
    library_input only[]{{"one", single}};
    check(build_library(only, formats).failed(), "缺失请求目标");
    check(single.targets.size() == 1 && single.targets.front().profile == profile,
          "单目标制品夹带验证目标");
  }
}
