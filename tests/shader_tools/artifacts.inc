// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

template <class T>
concept borrows_temporary_code = requires(T entry) { std::move(entry).code_view(); };
template <class T>
concept borrows_temporary_name = requires(T item) { std::move(item).view(); };
template <class T>
concept borrows_temporary_arguments = requires(T entry) { std::move(entry).arguments(); };
static_assert(!borrows_temporary_arguments<entry_artifact>);
static_assert(!borrows_temporary_code<entry_artifact>);
static_assert(!std::is_aggregate_v<entry_artifact>);
static_assert(std::is_same_v<decltype(std::declval<entry_artifact&>().code()),
                             const entry_artifact::payload&>);
static_assert(!borrows_temporary_name<specialization_constant>);

void standard_surface_contract() {
  portable_interface layout{"main", stage::fragment, {}, {}};
  resource_layout block{0, 0, binding_kind::uniform_buffer, {}};
  block.min_size = 48;
  for (auto name : {"base_color", "emission_metallic", "surface_factors"})
    block.fields.push_back({static_cast<std::uint32_t>(block.fields.size() * 16), 16, 1, 0, name,
                            scalar_kind::float32, 4});
  layout.resources.push_back(block);
  for (auto target : {shader_format::spirv, shader_format::wgsl}) {
    auto resolved = resolve_standard_surface(target, layout);
    check(resolved.ok() && resolved.value().byte_size() == 48, "标准表面布局");
    auto& fields = layout.resources.front().fields;
    std::swap(fields[0].offset, fields[1].offset);
    check(resolve_standard_surface(target, layout).failed(), "标准表面必须拒绝物理错位");
    std::swap(fields[0].offset, fields[1].offset);
    fields[0].size = 12;
    check(resolve_standard_surface(target, layout).failed(), "标准表面必须拒绝截断向量");
    fields[0].size = 16;
  }
}
void portable_budget_contract() {
  specialization_constant parameter{"sample_count", 3, 8};
  auto view = parameter.view();
  check(view.name.data() == parameter.name.data() && view.id == 3 && view.default_value == 8,
        "特化项视图必须借用原名并保留编号和默认值");
  portable_interface layout{"main", stage::fragment, {}, {}};
  for (auto [kind, limit] :
       {std::pair{binding_kind::uniform_buffer, 12u}, std::pair{binding_kind::texture, 16u},
        std::pair{binding_kind::sampler, 16u}, std::pair{binding_kind::read_only_storage, 4u}}) {
    layout.execution = kind == binding_kind::read_only_storage ? stage::vertex : stage::fragment;
    layout.resources.clear();
    for (unsigned i = 0; i < limit; ++i)
      layout.resources.push_back({i % 4, i, kind, {}});
    check(validate_portable_budget(layout).ok(), "阶段额度边界");
    layout.resources.push_back({0, limit, kind, {}});
    auto excess = validate_portable_budget(layout);
    check(excess.failed() &&
              excess.error().location == "main [0][" + caors::string(std::to_string(limit)) + "]",
          "跨组资源未累计或位置错误");
  }
  layout.execution = stage::compute;
  layout.workgroup[0] = 2;
  layout.workgroup[1] = 1;
  layout.workgroup[2] = 64;
  layout.resources = {{0, 0, binding_kind::storage_buffer, {}, {}, 134217728},
                      {0, 1, binding_kind::uniform_buffer, {}, {}, 16384}};
  check(validate_portable_budget(layout).ok(), "计算范围上界");
  for (auto& r : layout.resources) {
    ++r.min_size;
    check(validate_portable_budget(layout).failed(), "缓冲区超限");
    --r.min_size;
  }
  layout.resources.front().group = 1;
  check(validate_portable_budget(layout).failed(), "计算管线不能绑定第二组");
  layout.resources.clear();
  for (auto x : {0u, 3u, UINT32_MAX}) {
    layout.workgroup[0] = x;
    check(validate_portable_budget(layout).failed(), "工作组非法尺寸");
  }
  layout.workgroup[0] = 1;
  layout.workgroup[2] = 65;
  check(validate_portable_budget(layout).failed(), "工作组 Z 超限");
}

void artifacts(validation_tools tools) {
  standard_surface_contract();
  portable_budget_contract();
  const caors::string vertex = R"(
struct Out {float4 position:SV_Position; float2 uv:TEXCOORD0;};
[shader("vertex")] Out vs(uint i:SV_VertexID){Out o;o.position=float4(i,0,0,1);o.uv=float2(i,1);return o;}
)";
  const caors::string fragment = R"(
[shader("fragment")] float4 fs(float2 uv:TEXCOORD0):SV_Target{return float4(uv,0,1);}
)";
  const target_profile both[] = {{shader_format::wgsl, "portable"},
                                 {shader_format::spirv, "portable"}};
  auto build = [](caors::string a, caors::string b, std::span<const target_profile> targets,
                  validation_tools validators) {
    source_snapshot snapshot{
        {}, [&](std::string_view path) -> build_result<std::optional<caors::string>> {
          if (path == "first.slang")
            return std::optional{a};
          if (path == "second.slang")
            return std::optional{b};
          return std::optional<caors::string>{};
        }};
    auto opened = build_session::open(snapshot, validators);
    auto& session = opened.value();
    std::string_view roots[] = {"first.slang", "second.slang"};
    auto catalog = session.analyze(std::span(roots).first(b.empty() ? 1 : 2));
    if (catalog.failed())
      throw std::runtime_error((catalog.error().detail.message).c_str());
    auto shader = session.resolve(catalog.value(), {});
    if (shader.failed())
      throw std::runtime_error((shader.error().detail.message).c_str());
    auto plan = session.plan(shader.value(), {"default", {}, targets});
    if (plan.failed())
      throw std::runtime_error((plan.error().detail.message).c_str());
    auto foreign = build_session::open(snapshot, validators);
    check(foreign.value().compile(plan.value()).failed(), "跨会话编译");
    auto sources = std::span(roots).first(b.empty() ? 1 : 2);
    auto full = session.compile(plan.value());
    // 重复验证仍须拒绝阶段不匹配和工具失败，命中不能改变程序摘要。
    granit::shader_tools::detail::validation_cache cache{session};
    for (int i = 0; i < 2; ++i) {
      auto repeated = cache.compile(plan.value());
      check(repeated.ok() == full.ok(), "复用阶段校验改变了程序结果");
      if (full.ok())
        check(repeated.value().fingerprint == full.value().fingerprint, "复用阶段校验改变了摘要");
      else
        check(repeated.error().where == full.error().where, "复用阶段校验改变了错误阶段");
    }
    auto simple = session.compile_program(sources, targets);
    check(full.ok() == simple.ok(), "默认 Program 编译结果不一致");
    if (full.ok()) {
      check(full.value().targets.size() == simple.value().targets.size(), "目标数不一致");
      for (std::size_t i = 0; i < full.value().targets.size(); ++i) {
        const auto& a1 = full.value().targets[i].entries;
        const auto& a2 = simple.value().targets[i].entries;
        check(a1.size() == a2.size(), "入口数不一致");
        for (std::size_t j = 0; j < a1.size(); ++j)
          check(encode_stage(a1[j]).value() == encode_stage(a2[j]).value(), "阶段制品不一致");
      }
    } else {
      check(full.error().where == simple.error().where, "诊断阶段不一致");
    }
    check(session.compile_program(sources, {}).failed(), "空目标列表");
    return simple;
  };
  auto require = [](const auto& result) {
    if (result.failed())
      throw std::runtime_error(
          (result.error().detail.location + " " + result.error().detail.message).c_str());
  };
  {
    caors::string source = vertex + fragment;
    auto reader = [&](std::string_view path) -> build_result<std::optional<caors::string>> {
      return path == "m.slang" ? std::optional{source} : std::optional<caors::string>{};
    };
    auto session = build_session::open({{}, reader}, tools).value();
    std::string_view roots[] = {"m.slang"};
    auto catalog = session.analyze(roots).value();
    auto initial = session.resolve(catalog, {}).value();
    program_request request{"default", {}, both};
    auto baseline = session.compile(session.plan(initial, request).value()).value();
    auto migrate = [&](auto& prior, auto settings) {
      return session.migrate_pairing(catalog, prior, settings, request, baseline);
    };
    auto explicit_pair = migrate(initial, initial.programs());
    require(explicit_pair);
    auto restored = session.migrate_pairing(catalog, explicit_pair.value(), {}, request, baseline);
    require(restored);
    check(restored.value().revision() == initial.revision(), "往返迁移改变了身份");
    auto wrong = initial.programs().front();
    wrong.key = "other";
    check(migrate(initial, std::span{&wrong, 1}).failed(), "静默切换程序键");
    source += R"([shader("fragment")] float4 extra():SV_Target{return 1;})";
    auto expanded = build_session::open({{}, reader}, tools).value();
    check(expanded
              .migrate_pairing(expanded.analyze(roots).value(), explicit_pair.value(), {}, request,
                               baseline)
              .failed(),
          "自动迁移存在歧义");
    auto other = initial.programs().front();
    auto expanded_catalog = expanded.analyze(roots).value();
    auto extra = std::ranges::find(expanded_catalog.entries(), "extra", &entry_ref::function);
    check(extra != expanded_catalog.entries().end(), "未发现新增入口");
    other.entries.back() = *extra;
    check(expanded.migrate_pairing(expanded_catalog, initial, {&other, 1}, request, baseline)
              .failed(),
          "同键静默重绑入口");
    auto invalid = baseline;
    invalid.targets.front().entries.front().layout.resources.push_back({});
    check(session.migrate_pairing(catalog, initial, initial.programs(), request, invalid).failed(),
          "未复查接口");
    baseline.dependencies.front().text += " ";
    check(migrate(initial, initial.programs()).failed(), "未复查依赖");
  }
  auto linked = build(vertex + fragment, "", both, tools);
  require(linked);
  auto& result = linked.value();
  check(result.targets.size() == 2 && !result.targets[0].entries.empty() &&
            !result.targets[1].entries.empty() &&
            result.targets[0].entries.front().code_view().format() !=
                result.targets[1].entries.front().code_view().format(),
        "两端制品必须带不同的目标标识");
  for (const auto& output : result.targets) {
    for (auto entry : output.entries) {
      auto code = entry.code_view();
      check(code.format() == output.profile.format, "代码视图与请求目标不一致");
      if (auto* words = std::get_if<caors::vector<std::uint32_t>>(&entry.code()))
        check(code.data() == words->data() && code.count() == words->size(), "字序列视图不匹配");
      else {
        auto& text = std::get<caors::string>(entry.code());
        check(code.data() == text.data() && code.count() == text.size(), "文本视图不匹配");
      }
      auto encoded = encode_stage(entry);
      check(encoded.ok() && encode_stage(entry).value() == encoded.value(), "阶段编码不确定");
      // GRSH v2 使用独立的 32 位小端编号，不能直接写入枚举底层值。
      const auto id = output.profile.format == shader_format::spirv ? 1 : 2;
      const auto& bytes = encoded.value();
      check(bytes.size() >= 12 && std::to_integer<int>(bytes[8]) == id && bytes[9] == std::byte{} &&
                bytes[10] == std::byte{} && bytes[11] == std::byte{},
            "GRSH 目标编号变化");
      entry.emitted_name.clear();
      check(encode_stage(entry).failed(), "入口不一致仍能编码");
    }
  }
  check(result.targets.size() == 2 && result.targets[0].entries.size() == 2 &&
            result.targets[1].entries.size() == 2 &&
            !std::get<caors::vector<std::uint32_t>>(result.targets[0].entries[0].code()).empty() &&
            !std::get<caors::string>(result.targets[1].entries[1].code()).empty() &&
            result.targets[0].entries[0].emitted_name == "vs" &&
            result.targets[1].entries[1].emitted_name == "fs",
        "双端图形输出");
  // 源码显式特化混排的类型和值形参。零和 false 都是有效实参。
  auto specialize =
      [&](caors::string args) {
        return build(vertex, R"(
T select_value<T, let Channel : int, let Flip : bool>(T a, T b) {
  if (Flip) return Channel == 0 ? b : a;
  return Channel == 0 ? a : b;
}
[shader("fragment")] float4 fs(float2 uv:TEXCOORD0):SV_Target {
  return select_value<)" + args + R"(>(float4(uv,0,1), float4(1,0,uv));
})",
                     both, tools);
      };
  auto original = specialize("float4, 0, false");
  auto channel = specialize("float4, 1, false");
  auto flipped = specialize("float4, 0, true");
  require(original);
  require(channel);
  require(flipped);
  for (std::size_t i = 0; i < 2; ++i) {
    const auto& entry = original.value().targets.at(i).entries.at(1);
    const auto& other = channel.value().targets.at(i).entries.at(1);
    const auto& flip = flipped.value().targets.at(i).entries.at(1);
    check(entry.source.execution == stage::fragment && entry.code() != other.code() &&
              entry.code() != flip.code() && entry.layout.resources == other.layout.resources &&
              entry.layout.resources == flip.layout.resources,
          "泛型特化未改变目标代码或意外改变了绑定");
  }
  {
    auto reader = [&](std::string_view path) -> build_result<std::optional<caors::string>> {
      if (path == "generic.slang")
        return std::optional{vertex + R"(
[shader("fragment")] float4 fs<let N:int, T : IFloat, let Flip:bool, let Bias:uint>(
    float2 uv:TEXCOORD0):SV_Target {
  return float4(uv, Flip ? 1 : N, Bias);
})"};
      return std::optional<caors::string>{};
    };
    auto validators = tools;
    validators.revision = caors::sha256_digest{};
    auto session = build_session::open({{}, reader}, validators).value();
    std::string_view roots[] = {"generic.slang"};
    auto catalog = session.analyze(roots);
    require(catalog);
    auto shader = session.resolve(catalog.value(), {});
    require(shader);
    generic_argument args[] = {0, generic_type::float32, false, 1u};
    entry_specialization spec[] = {{stage::fragment, args}, {stage::fragment, args}};
    auto plan = [&](std::size_t count = 1) {
      return session.plan(shader.value(), {"default", {}, both, std::span(spec).first(count)});
    };
    check(plan(2).failed(), "重复特化");
    spec[0].execution = stage::compute;
    check(plan().failed(), "无关阶段");
    spec[0].execution = stage::fragment;
    auto base = plan();
    require(base);
    args[0] = 1;
    auto changed = plan();
    require(changed);
    check(base.value().key() == changed.value().key() &&
              base.value().fingerprint() != changed.value().fingerprint(),
          "特化指纹");
    program_cache cache(2);
    auto a = cache.compile(session, base.value());
    require(a);
    auto b = cache.compile(session, changed.value());
    require(b);
    const generic_argument expected[] = {0, generic_type::float32, false, 1u};
    entry_specialization original[] = {{stage::fragment, expected}};
    batch_request requests[] = {{{"default", {}, both, std::span(spec).first(1)}},
                                {{"default", {}, both, original}}};
    auto ordered = cache.compile_batch(session, shader.value(), requests);
    require(ordered);
    check(ordered.value()[0].artifact == b.value().artifact &&
              ordered.value()[1].artifact == a.value().artifact,
          "同键异参被合并");
    for (std::size_t i = 0; i < 2; ++i) {
      const auto& first = a.value().artifact->targets.at(i).entries;
      const auto& second = b.value().artifact->targets.at(i).entries;
      check(first.at(0).arguments().empty() && second.at(0).arguments().empty(),
            "片元实参泄漏到顶点入口");
      check(std::ranges::equal(first.at(1).arguments(), expected) &&
                std::ranges::equal(second.at(1).arguments(), args),
            "制品未保留实际的有序泛型实参");
      check(first.at(1).code() != second.at(1).code(), "入口实参未生效");
    }
    auto retained = a.value().artifact->targets.at(0).entries.at(1);
    check(retained.arguments().data() !=
                  a.value().artifact->targets.at(0).entries.at(1).arguments().data() &&
              std::ranges::equal(retained.arguments(), expected),
          "制品副本未独立持有实参");
    auto missing = session.compile(plan(0).value());
    check(missing.failed() && missing.error().detail.message.starts_with("fs "), "缺少泛型实参");
    args[0] = false;
    auto wrong = plan();
    check(wrong.value().fingerprint() != base.value().fingerprint() &&
              cache.compile(session, wrong.value()).failed(),
          "错误类型命中缓存");
    args[0] = 0;
    args[1] = 0;
    check(session.compile(plan().value()).failed(), "类型槽位接受整数");
    args[1] = generic_type::int32;
    check(session.compile(plan().value()).failed(), "类型约束失效");
    args[1] = static_cast<generic_type>(-1);
    check(plan().failed(), "未知类型实参");
  }
  const caors::string with_constant = R"(
[SpecializationConstant] const int sample_count = 4;
[shader("fragment")] float4 fs(float2 uv:TEXCOORD0):SV_Target {
  return float4(uv,float(sample_count),1);
})";
  for (const auto& profile : both) {
    auto single = build(vertex, with_constant, std::span(&profile, 1), tools);
    require(single);
    auto& entries = single.value().targets.front().entries;
    check(entries.front().constants.empty() && entries.back().constants.size() == 1 &&
              entries.back().constants.front().name == "sample_count" &&
              entries.back().constants.front().default_value == 4,
          "单目标特化项丢失");
  }
  auto unsupported = build(vertex, R"(
[SpecializationConstant] const float amount = 0.5;
[shader("fragment")] float4 fs(float2 uv:TEXCOORD0):SV_Target {
  return float4(uv,amount,1);
})",
                           both, tools);
  check(unsupported.failed(), "未支持的特化类型被接受");
  auto separate = build(vertex, fragment, both, tools);
  require(separate);
  check(separate.value().dependencies.size() == 2, "跨模块依赖");
  auto mismatch = build(
      vertex,
      R"([shader("fragment")] float4 fs(float3 uv:TEXCOORD0):SV_Target{return float4(uv,1);})",
      both, tools);
  check(mismatch.failed() && mismatch.error().where == step::validate, "阶段类型不一致");
  auto flat = build(
      vertex,
      R"([shader("fragment")] float4 fs(nointerpolation float2 uv:TEXCOORD0):SV_Target{return float4(uv,0,1);})",
      both, tools);
  check(flat.failed() && flat.error().where == step::validate, "插值不匹配");
  auto bad_location = build(
      vertex,
      R"([shader("fragment")] float4 fs([[vk::location(2)]] float2 uv:TEXCOORD0):SV_Target{return float4(uv,0,1);})",
      both, tools);
  check(bad_location.failed() && bad_location.error().where == step::validate, "位置不匹配");
  const caors::string uniform = R"(
struct Data {float4 color;};
[[vk::binding(0,0)]] ConstantBuffer<Data> params;
)";
  const caors::string bound_vs =
      R"([shader("vertex")] float4 vs():SV_Position {return params.color;})";
  const caors::string bound_fs =
      R"([shader("fragment")] float4 fs():SV_Target {return params.color;})";
  auto shared = build(uniform + bound_vs + bound_fs, "", both, tools);
  require(shared);
  check(shared.value().targets[0].entries[0].layout.resources.size() == 1 &&
            shared.value().targets[1].entries[1].layout.resources.size() == 1,
        "共享绑定");
  auto conflict = build(uniform + bound_vs, R"(
[[vk::binding(0,0)]] Texture2D<float4> image;
[shader("fragment")] float4 fs():SV_Target {return image.Load(int3(0,0,0));}
)",
                        both, tools);
  check(conflict.failed() && conflict.error().where == step::validate, "跨入口绑定类型冲突");
  const caors::string other = R"(
struct Other { uint4 rgba; };
[[vk::binding(0,0)]] ConstantBuffer<Other> data;
[shader("fragment")] float4 fs():SV_Target {return float4(data.rgba);}
)";
  auto field_conflict = build(uniform + bound_vs, other, both, tools);
  auto web = build(uniform + bound_vs + bound_fs, "", {both, 1}, tools);
  require(web);
  check(web.value().targets.size() == 1 &&
            web.value().targets.front().profile.format == shader_format::wgsl &&
            web.value().targets.front().digest == shared.value().targets[1].digest,
        "仅交付请求的 WGSL");
  auto web_conflict = build(uniform + bound_vs, other, {both, 1}, tools);
  check(web_conflict.failed() && web_conflict.error().where == step::validate,
        "WGSL 等长异型字段冲突");
  check(field_conflict.failed() && field_conflict.error().where == step::validate,
        "等长异型字段冲突");
  auto invalid_group = build(R"(
struct Data {float4 color;};
[[vk::binding(0,4)]] ConstantBuffer<Data> params;
)" + bound_vs + bound_fs,
                             "", both, tools);
  check(invalid_group.failed(), "超出组预算");
  auto uniforms = [](unsigned count) {
    caors::string declarations = "struct Data {float4 value;};\n";
    caors::string body = "[shader(\"fragment\")] float4 fs():SV_Target {return 0";
    for (unsigned i = 0; i < count; ++i) {
      auto name = "data" + caors::string(std::to_string(i));
      declarations += "[[vk::binding(" + caors::string(std::to_string(i)) + "," +
                      caors::string(std::to_string(i % 4)) + ")]] ConstantBuffer<Data> " + name +
                      ";\n";
      body += "+" + name + ".value";
    }
    return declarations + body + ";}";
  };
  const caors::string plain_vs = R"([shader("vertex")] float4 vs():SV_Position {return 1;})";
  require(build(plain_vs + uniforms(12), "", both, tools));
  auto too_many = build(plain_vs + uniforms(13), "", both, tools);
  check(too_many.failed() && too_many.error().where == step::validate &&
            too_many.error().detail.message.find("Uniform") != caors::string::npos,
        "阶段预算未阻止交付");
  auto wide = build(
      R"([shader("vertex")] float4 vs([[vk::location(16)]] float4 p:POSITION):SV_Position {return p;})" +
          uniforms(1),
      "", both, tools);
  check(wide.failed() && wide.error().where == step::validate &&
            wide.error().detail.message.find("16") != caors::string::npos,
        "顶点位置超限");
  for (const auto& profile : both) {
    auto oversized =
        build(R"([shader("compute")][numthreads(16,16,1)] void cs(){})", "", {&profile, 1}, tools);
    check(oversized.failed() && oversized.error().where == step::validate &&
              oversized.error().detail.message.find("128") != caors::string::npos,
          "计算工作组预算");
  }
  auto shared_memory = [](unsigned count) {
    return "groupshared uint store[" + caors::string(std::to_string(count)) + R"(];
[[vk::binding(0,0)]] RWStructuredBuffer<uint> dest;
[shader("compute")][numthreads(8,1,1)] void cs(uint i:SV_GroupIndex) {
  store[i] = i;
  GroupMemoryBarrierWithGroupSync();
  dest[i] = store[(i+1)%8];
})";
  };
  require(build(shared_memory(4096), "", both, tools));
  for (const auto& profile : both) {
    auto excess = build(shared_memory(4097), "", {&profile, 1}, tools);
    check(excess.failed() && excess.error().where == step::validate &&
              excess.error().detail.message.find("16384") != caors::string::npos,
          "共享存储超限");
  }
  auto no_validator = build(vertex, fragment, {both + 1, 1}, {});
  check(no_validator.failed() && no_validator.error().where == step::validate, "缺失验证器");
  auto no_tint = tools;
  no_tint.tint.clear();
  auto partial = build(vertex, fragment, both, no_tint);
  check(partial.failed() && partial.error().where == step::validate, "第二目标失败");
  auto native = build(vertex, fragment, {both + 1, 1}, no_tint);
  require(native);
  check(native.value().targets.size() == 1 &&
            native.value().targets[0].digest == separate.value().targets[0].digest &&
            native.value().fingerprint != separate.value().fingerprint,
        "单目标输出");
  auto compute =
      build(R"([shader("compute")][numthreads(2,1,1)] void cs(){})", "", {both, 1}, tools);
  require(compute);
  check(compute.value().targets[0].entries[0].layout.workgroup[0] == 2, "WGSL 计算输出");
}
