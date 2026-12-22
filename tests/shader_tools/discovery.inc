// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

void pairings() {
  auto open = [](caors::string source, unsigned revision) {
    source_snapshot snapshot{{},
                             [source = std::move(source)](std::string_view path)
                                 -> build_result<std::optional<caors::string>> {
                               if (path == "root.slang")
                                 return std::optional{source};
                               return std::optional<caors::string>{};
                             }};
    snapshot.revision[0] = static_cast<std::byte>(revision);
    auto session = build_session::open(std::move(snapshot));
    check(session.ok(), "打开配对会话");
    return std::move(session.value());
  };
  std::string_view roots[] = {"root.slang"};
  auto analyze = [&](build_session& session) {
    auto catalog = session.analyze(roots);
    if (catalog.failed())
      throw std::runtime_error((catalog.error().detail.message).c_str());
    return std::move(catalog.value());
  };
  const caors::string vs = R"([shader("vertex")] float4 vs():SV_Position {return 0;}
)";
  const caors::string fs = R"([shader("fragment")] float4 fs():SV_Target {return 1;}
)";
  auto first = open(vs + fs, 1);
  auto catalog = analyze(first);
  auto initial = first.resolve(catalog, {});
  check(initial.ok() && initial.value().programs().size() == 1 &&
            initial.value().programs()[0].key == "default" &&
            initial.value().rules().programs[0].scope == feature_scope::exact,
        "自动配对");
  auto saved = initial.value().programs();
  import_request restore{import_kind::reimport,
                         pairing_source::automatic,
                         {},
                         previous_import{initial.value().authority(), saved}};
  auto newer = open(vs + fs + R"([shader("fragment")] float4 other():SV_Target {return 2;})", 2);
  auto expanded = analyze(newer);
  check(newer.resolve(catalog, {}).failed(), "快照混用");
  check(newer.resolve(expanded, {}).failed(), "多片元歧义");
  auto restored = newer.resolve(expanded, restore);
  check(restored.ok() && restored.value().programs()[0] == saved[0] &&
            restored.value().revision() != initial.value().revision(),
        "新增入口不抢占");
  auto missing = open(vs, 3);
  auto depth = analyze(missing);
  check(missing.resolve(depth, restore).failed() && missing.resolve(depth, {}).failed(),
        "旧入口消失及隐式纯深度");
  check(first.resolve(catalog, {import_kind::reimport}).failed(), "缺失历史");
  auto edited = open(vs + R"([shader("fragment")] float4 fs():SV_Target {return 2;})", 5);
  auto same = edited.resolve(analyze(edited), restore);
  check(same.ok() && same.value().programs()[0] == saved[0], "函数体变化保留配对");
  auto changed_type = open(vs + R"([shader("fragment")] float2 fs():SV_Target {return 1;})", 6);
  auto conflict = changed_type.resolve(analyze(changed_type), restore);
  check(conflict.failed() && conflict.error().where == step::resolve &&
            conflict.error().detail.location == "default",
        "签名变化");
  auto compute = open(R"([shader("compute")][numthreads(1,1,1)] void cs(){})", 4);
  auto cs = compute.resolve(analyze(compute), {});
  check(cs.ok() && cs.value().programs()[0].entries[0].execution == stage::compute, "单计算入口");

  auto resolve_settings = [&] {
    auto vertex = saved[0].entries[0], fragment = saved[0].entries[1];
    auto added = std::ranges::find(expanded.entries(), "other", &entry_ref::function);
    check(added != expanded.entries().end(), "新增入口");
    caors::string name = "material_feature_long_name", macro = "MATERIAL_FEATURE_LONG_MACRO";
    feature_encoding domain[] = {{1, 9}};
    feature_definition feature{
        {name, "f"}, caors::guid::from_bytes({1}), feature_source::material, macro, domain, 1};
    program_definition programs[] = {{{"lit", "l"}, {&feature.id, 1}, feature_scope::exact},
                                     {{"depth", "d"}, {}, feature_scope::exact}};
    symbol prop{"albedo", "a"}, state{"solid", "s"};
    pass_definition pass{{"forward", "p"}, state, {&prop, 1}, programs[0].id};
    definition rules{{&prop, 1}, {&feature, 1}, {&state, 1}, {&pass, 1}, programs};
    program_selection settings[] = {{"lit", {fragment, vertex}}, {"depth", {vertex}}};
    import_request request{import_kind::initial, pairing_source::settings, settings, {}, rules};
    settings[1].key = "lit";
    check(newer.resolve(expanded, request).failed(), "重复 Program 键");
    settings[1].key = "depth";
    settings[1].entries = {fragment};
    check(newer.resolve(expanded, request).failed(), "孤立片元");
    settings[1].entries = {vertex};
    auto result = newer.resolve(expanded, request);
    check(result.ok(), "显式共享顶点与纯深度");
    request.kind = import_kind::reimport;
    request.previous = previous_import{pairing_source::automatic, saved};
    check(newer.resolve(expanded, request).failed(), "来源切换");
    request.previous = previous_import{pairing_source::settings, result.value().programs()};
    std::ranges::reverse(settings[0].entries);
    auto repeated = newer.resolve(expanded, request);
    check(repeated.ok() && repeated.value().revision() == result.value().revision(),
          "配对顺序无关");
    settings[0].entries[1] = *added;
    check(newer.resolve(expanded, request).failed(), "同键换绑");
    settings[0].entries[1] = fragment;
    domain[0].macro_value = 10;
    auto changed = newer.resolve(expanded, request);
    check(changed.ok() && changed.value().revision() != result.value().revision(), "规则参与修订");
    programs[0].id.name = "other";
    request.rules.passes = {};
    check(newer.resolve(expanded, request).failed(), "孤立规则");
    return std::move(result.value());
  };
  auto shader = resolve_settings();
  newer = std::move(first);
  auto projected = project_variant(shader.rules(), {"lit", ""}, {});
  check(projected.ok() && projected.value().macros.size() == 1 &&
            projected.value().macros[0].value == 9 &&
            projected.value().macros[0].name == "MATERIAL_FEATURE_LONG_MACRO" &&
            shader.rules().passes[0].properties[0].name == "albedo",
        "规则与嵌套引用寿命");
}
void planning() {
  static_assert(!std::is_default_constructible_v<program_plan>);
  const caors::string source = R"(
#ifndef DETAIL
#define DETAIL 0
#endif
[shader("vertex")] float4 vs():SV_Position {return 0;}
#if DETAIL != 2
[shader("fragment")] float4 fs():SV_Target {return DETAIL;}
#endif
)";
  auto open = [&](unsigned revision) {
    source_snapshot snapshot{
        {}, [text = source](std::string_view path) -> build_result<std::optional<caors::string>> {
          if (path == "root.slang")
            return std::optional{text};
          return std::optional<caors::string>{};
        }};
    snapshot.revision[0] = static_cast<std::byte>(revision);
    auto created = build_session::open(std::move(snapshot));
    check(created.ok(), "打开计划会话");
    return std::move(created.value());
  };
  constexpr auto guid = caors::guid::from_bytes({3});
  auto resolve = [&](build_session& session, bool conditional = false) {
    std::string_view roots[] = {"root.slang"};
    shader_macro macros[] = {{"DETAIL", 0}};
    analysis_case cases[] = {{"base", macros}};
    auto catalog = conditional ? session.analyze(roots, cases) : session.analyze(roots);
    if (catalog.failed())
      throw std::runtime_error((catalog.error().detail.message).c_str());
    auto entries = catalog.value().entries();
    auto vs = std::ranges::find(entries, stage::vertex, &entry_ref::execution);
    check(vs != entries.end(), "顶点入口");
    feature_encoding domain[] = {{0, 0}, {1, 1}, {2, 2}};
    feature_definition f{
        {"detail", "feature"}, guid, feature_source::material, "DETAIL", domain, 0};
    program_selection selected[] = {{"surface", {entries.begin(), entries.end()}},
                                    {"depth", {*vs}}};
    program_definition rules[] = {{{"surface", "lit"}, {&f.id, 1}, feature_scope::exact},
                                  {{"depth", "depth"}, {}, feature_scope::exact}};
    auto shader = session.resolve(catalog.value(), {import_kind::initial,
                                                    pairing_source::settings,
                                                    selected,
                                                    {},
                                                    {{}, {&f, 1}, {}, {}, rules}});
    if (shader.failed())
      throw std::runtime_error((shader.error().detail.message).c_str());
    return std::move(shader.value());
  };
  target_profile both[] = {{shader_format::wgsl, "portable"}, {shader_format::spirv, "portable"}};
  target_profile duplicate[] = {both[0], both[0]}, invalid[] = {{shader_format::spirv, "unknown"}};
  feature_input detail[] = {{guid, feature_source::material, 1, "material"}};
  auto session = open(1);
  auto shader = resolve(session);
  target_profile unknown[] = {{shader_format::invalid, "portable"}};
  check(session.plan(shader, {"surface", detail, unknown}).failed(), "接受了无效格式");
  auto initial = session.plan(shader, {"surface", detail, both});
  if (initial.failed())
    throw std::runtime_error((initial.error().detail.message).c_str());
  auto plan = std::move(initial.value());
  check(session.owns(plan) && plan.targets()[0].format == shader_format::spirv &&
            plan.key().features.size() == 1 && plan.key().features[0].value == 1,
        "目标规范化与投影");
  std::ranges::reverse(both);
  auto reordered = session.plan(shader, {"surface", detail, both});
  check(reordered.ok() && reordered.value().fingerprint() == plan.fingerprint(), "目标顺序无关");
  feature_input zero[] = {{guid, feature_source::material, 0, "zero"}};
  auto defaulted = session.plan(shader, {"surface", {}, both});
  auto explicit_zero = session.plan(shader, {"surface", zero, both});
  check(defaulted.ok() && explicit_zero.ok() &&
            defaulted.value().fingerprint() == explicit_zero.value().fingerprint() &&
            defaulted.value().fingerprint() != plan.fingerprint(),
        "默认值、显式零与有效变化");
  auto single = session.plan(shader, {"surface", detail, {both, 1}});
  check(single.ok() && single.value().key() == plan.key() &&
            single.value().fingerprint() != plan.fingerprint(),
        "目标不影响逻辑键");
  check(session.plan(shader, {"surface", {}, duplicate}).failed() &&
            session.plan(shader, {"surface", {}, invalid}).failed() &&
            session.plan(shader, {"surface", {}, {}}).failed() &&
            session.plan(shader, {"missing", {}, both}).failed(),
        "非法计划");
  auto depth = session.plan(shader, {"depth", detail, both});
  auto empty = session.plan(shader, {"depth", {}, both});
  check(depth.ok() && empty.ok() && depth.value().key().features.empty() &&
            depth.value().fingerprint() == empty.value().fingerprint(),
        "未消费维度不影响指纹");
  auto conditional = resolve(session, true);
  check(session.plan(conditional, {"surface", {}, both}).ok() &&
            session.plan(conditional, {"surface", detail, both}).failed(),
        "条件宏冲突");
  detail[0].value = 2;
  auto missing = session.plan(shader, {"surface", detail, both});
  check(missing.failed() && missing.error().where == step::plan, "宏投影后入口消失");
  detail[0].value = 3;
  check(session.plan(shader, {"depth", detail, both}).failed(), "先检查完整输入再投影");
  detail[0].value = 1;
  auto moved = std::move(session);
  auto same = open(1);
  auto other = open(2);
  check(!session.owns(plan) && moved.owns(plan) && !same.owns(plan) &&
            other.plan(shader, {"surface", detail, both}).failed(),
        "会话身份与快照");
  auto updated = other.plan(resolve(other), {"surface", detail, both});
  check(updated.ok() && updated.value().fingerprint() != plan.fingerprint(), "快照变化");
  auto worker = std::async(std::launch::async, [&] {
    if (moved.owns(plan) || moved.plan(shader, {"surface", detail, both}).ok())
      return false;
    auto local = open(1);
    auto built = local.plan(resolve(local), {"surface", detail, both});
    return built.ok() && !local.owns(plan) && local.owns(built.value()) &&
           built.value().fingerprint() == plan.fingerprint();
  });
  check(worker.get(), "跨线程独立重建与身份隔离");
  auto replacement = same.plan(shader, {"surface", detail, both});
  check(replacement.ok(), "创建替代会话计划");
  moved = std::move(same);
  check(moved.owns(replacement.value()) && !same.owns(replacement.value()), "移动赋值转移计划身份");
  check(!moved.owns(plan) && plan.key().program == "surface" && plan.targets().size() == 2,
        "会话覆盖与计划寿命");
}
void discovery() {
  static_assert(!std::is_copy_constructible_v<build_session>);
  static_assert(!std::is_default_constructible_v<source_catalog>);
  check(build_session::open({}).failed(), "空读取器");
  std::string_view roots[] = {"demo.slang", "library.slang"};
  const shader_macro on[] = {{"VERT", 1}}, off[] = {{"VERT", 0}};
  const analysis_case cases[] = {{"vertex", on}, {"fragment", off}};
  int hits = 0;
  build_session* current = nullptr;
  bool blocked = false;
  auto reader = [&](std::string_view path) -> build_result<std::optional<caors::string>> {
    if (path == "demo.slang") {
      blocked = current->analyze(roots).failed();
      return std::optional<caors::string>{R"(
#include "shared.slangh"
#ifndef VERT
#define VERT 0
#endif
#if VERT
[shader("vertex")] float4 vs(uint index:SV_VertexID):SV_Position {return color();}
#else
[shader("fragment")] float4 fs():SV_Target {return color();}
#endif
)"};
    }
    if (path == "shared.slangh") {
      ++hits;
      return std::optional<caors::string>{"float4 color(){ return 1; }"};
    }
    if (path == "library.slang")
      return std::optional<caors::string>{"float4 plain():SV_Target {return 1;}"};
    if (path == "compute.slang")
      return std::optional<caors::string>{R"([shader("compute")][numthreads(1,1,1)] void cs(){})"};
    if (path == "bad.slang")
      return std::optional<caors::string>{"#include \"broken.slangh\"\n"};
    if (path == "broken.slangh")
      return caors::unexpected{build_error{step::read, {"", "不可读"}, {}}};
    return std::optional<caors::string>{};
  };
  auto run = [&] {
    auto opened = build_session::open({{}, reader});
    check(opened.ok(), "打开会话");
    auto session = std::move(opened.value());
    current = &session;
    check(std::async(std::launch::async, [&] { return session.analyze(roots).failed(); }).get(),
          "跨线程拒绝");
    check(opened.value().analyze(roots).failed(), "移动后失效");
    auto found = session.analyze(roots, cases);
    if (found.failed())
      throw std::runtime_error((found.error().detail.message).c_str());
    check(blocked && hits == 1 && found.value().dependencies().size() == 3, "依赖快照");
    check(session.resolve(found.value(), {}).failed(), "互斥条件不得配对");
    auto repeated = session.analyze(roots, cases);
    check(repeated.ok() && repeated.value().revision() == found.value().revision(), "重复分析");
    auto single = session.analyze(roots);
    if (single.failed())
      throw std::runtime_error((single.error().detail.message).c_str());
    check(single.value().revision() != found.value().revision(), "条件摘要");
    std::string_view library[] = {"library.slang"};
    auto functions = session.analyze(library);
    check(functions.ok() && functions.value().entries().empty() &&
              std::ranges::any_of(functions.value().declarations(),
                                  [](const declaration& d) {
                                    return d.kind == declaration_kind::function &&
                                           d.name == "plain";
                                  }),
          "普通函数库声明");
    entry_request requested[] = {{"library.slang", "plain", stage::fragment}};
    const analysis_case manual[] = {{"manual", {}, requested}};
    auto explicit_result = session.analyze(library, manual);
    if (explicit_result.failed())
      throw std::runtime_error((explicit_result.error().detail.message).c_str());
    auto points = explicit_result.value().entries();
    check(points.size() == 1 && points[0].function == "plain" &&
              points[0].execution == stage::fragment,
          "未标注函数");
    requested[0].function = "missing";
    check(session.analyze(library, manual).failed(), "显式入口缺失");
    const analysis_case dup[] = {{"a", on}, {"a", off}};
    check(session.analyze(roots, dup).failed(), "重复条件");
    std::string_view invalid[] = {"../demo.slang"}, bad[] = {"bad.slang"},
                     compute[] = {"compute.slang"};
    check(session.analyze(invalid).failed() && session.analyze({}).failed(), "非法根模块");
    const shader_macro invalid_macros[] = {{"VERT", 1}, {"VERT", 0}};
    const analysis_case invalid_case[] = {{"invalid", invalid_macros}};
    auto rejected = session.analyze(roots, invalid_case);
    check(rejected.failed() && rejected.error().where == step::analyze &&
              rejected.error().condition == "invalid",
          "宏诊断");
    auto failure = session.analyze(bad, cases);
    check(failure.failed() && failure.error().where == step::read &&
              failure.error().detail.location == "broken.slangh" &&
              failure.error().condition == "vertex",
          "依赖读取诊断");
    auto cs = session.analyze(compute);
    check(cs.ok() && cs.value().entries().size() == 1 &&
              cs.value().entries()[0].execution == stage::compute,
          "失败后恢复");
    return std::move(found.value());
  };
  auto catalog = run();
  auto entries = catalog.entries();
  check(catalog.modules().size() == 2 && entries.size() == 2 && entries[0].module == "demo.slang" &&
            entries[0].execution == stage::vertex && entries[0].function == "vs" &&
            entries[0].condition == "vertex" && !entries[0].signature.empty() &&
            entries[1].execution == stage::fragment && entries[1].condition == "fragment",
        "条件入口及目录寿命");
}
