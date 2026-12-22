// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "input_hash.h"
#include "targets/target.h"
#include <algorithm>
#include <caors/containers/deque.h>
#include <caors/containers/string.h>
#include <caors/containers/vector.h>
#include <granit/shader_tools/compiler.h>
#include <slang.h>

namespace granit::shader_tools {
namespace {
auto fail(caors::string location, caors::string message, caors::string condition = {}) {
  return caors::unexpected{
      build_error{step::resolve, {std::move(location), std::move(message)}, std::move(condition)}};
}
using selections = caors::vector<program_selection>;
build_result<selections> normalize(std::span<const program_selection> input,
                                   const source_catalog& catalog, pairing_source authority) {
  if (input.empty())
    return fail({}, "缺少 Program 配对");
  selections result(input.begin(), input.end());
  std::ranges::sort(result, {}, &program_selection::key);
  std::string_view last;
  for (auto& [key, entries] : result) {
    if (key.empty() || key.find(char{}) != key.npos || key == last)
      return fail(key, "无效或重复的 Program 键");
    last = key;
    std::ranges::sort(entries, {}, &entry_ref::execution);
    bool compute = entries.size() == 1 && entries[0].execution == stage::compute;
    bool graphics = entries.size() == 2 && entries[0].execution == stage::vertex &&
                    entries[1].execution == stage::fragment;
    bool depth = entries.size() == 1 && entries[0].execution == stage::vertex;
    if (!compute && !graphics && !(depth && authority == pairing_source::settings))
      return fail(key, "无效的阶段组合");
    if (authority == pairing_source::automatic && (key != "default" || result.size() != 1))
      return fail(key, "无效的自动配对证据");
    for (const auto& entry : entries) {
      if (entry.condition != entries.front().condition)
        return fail(key, "入口条件不一致", entry.condition);
      if (std::ranges::count(catalog.entries(), entry) != 1)
        return fail(key, "入口缺失或签名不符 " + entry.module + " / " + entry.function,
                    entry.condition);
    }
  }
  return result;
}
}

struct shader_definition::storage {
  pairing_source authority;
  selections programs;
  caors::sha256_digest revision, snapshot_revision;
  caors::vector<source_catalog::condition_input> conditions;
  caors::deque<caors::string> strings;
  caors::deque<caors::vector<symbol>> lists;
  caors::deque<caors::vector<feature_encoding>> domains;
  caors::vector<feature_definition> features;
  caors::vector<pass_definition> passes;
  caors::vector<program_definition> scopes;
  definition rules;

  // 深拷贝 IR，追加字符串和列表时保持此前建立的视图有效。
  symbol own(symbol value) {
    return {strings.emplace_back(value.name), strings.emplace_back(value.location)};
  }
  std::span<const symbol> own(std::span<const symbol> values) {
    auto& list = lists.emplace_back();
    for (auto value : values)
      list.push_back(own(value));
    return list;
  }
  void copy_rules(definition input) {
    for (auto f : input.features) {
      f.id = own(f.id);
      f.macro = strings.emplace_back(f.macro);
      f.domain = domains.emplace_back(f.domain.begin(), f.domain.end());
      features.push_back(f);
    }
    for (auto& p : input.passes)
      passes.push_back({own(p.id), own(p.state), own(p.properties), own(p.program)});
    for (auto& p : input.programs)
      scopes.push_back({own(p.id), own(p.offline_features), p.scope});
    rules = {own(input.properties), features, own(input.states), passes, scopes};
  }

  bool fingerprint(const caors::sha256_digest& source) {
    detail::input_hash h;
    auto symbols = [&](std::span<const symbol> items) {
      if (!h.number(items.size()))
        return false;
      for (auto& x : items)
        if (!h.text(x.name))
          return false;
      return true;
    };
    if (!h.text("granit.definition.v1") || !h.hash.update(source).ok() ||
        !h.number(static_cast<unsigned>(authority)) || !h.number(programs.size()))
      return false;
    for (auto& p : programs) {
      if (!h.text(p.key) || !h.number(p.entries.size()))
        return false;
      for (auto& e : p.entries)
        if (!h.text(e.module) || !h.text(e.function) || !h.text(e.signature) ||
            !h.text(e.condition) || !h.stage(e.execution))
          return false;
    }
    if (!symbols(rules.properties) || !symbols(rules.states) || !h.number(features.size()))
      return false;
    for (auto& f : features) {
      if (!h.text(f.id.name) || !h.hash.update(std::as_bytes(std::span(f.guid.bytes()))).ok() ||
          !h.number(static_cast<unsigned>(f.source)) || !h.text(f.macro) ||
          !h.number(f.default_value.has_value()) ||
          (f.default_value && !h.number(*f.default_value)) || !h.number(f.domain.size()))
        return false;
      for (auto v : f.domain)
        if (!h.number(v.value) || !h.number(v.macro_value))
          return false;
    }
    if (!h.number(passes.size()))
      return false;
    for (auto& p : passes)
      if (!h.text(p.id.name) || !h.text(p.state.name) || !symbols(p.properties) ||
          !h.text(p.program.name))
        return false;
    if (!h.number(scopes.size()))
      return false;
    for (auto& p : scopes)
      if (!h.text(p.id.name) || !h.number(static_cast<unsigned>(p.scope)) ||
          !symbols(p.offline_features))
        return false;
    revision = h.hash.digest();
    return true;
  }
};

std::span<const program_selection> shader_definition::programs() const& { return data_->programs; }
definition shader_definition::rules() const& { return data_->rules; }
caors::sha256_digest shader_definition::revision() const { return data_->revision; }
pairing_source shader_definition::authority() const { return data_->authority; }

build_result<program_artifact>
build_session::compile_program(std::span<const std::string_view> roots,
                               std::span<const target_profile> targets) {
  auto catalog = analyze(roots);
  if (catalog.failed())
    return caors::unexpected{catalog.error()};
  auto shader = resolve(catalog.value(), {});
  if (shader.failed())
    return caors::unexpected{shader.error()};
  auto planned = plan(shader.value(), {"default", {}, targets});
  if (planned.failed())
    return caors::unexpected{planned.error()};
  return compile(planned.value());
}

build_result<shader_definition> build_session::resolve(const source_catalog& catalog,
                                                       import_request request) {
  if (!snapshot_ || thread_ != std::this_thread::get_id() || active_)
    return fail({}, "会话失效、跨线程或重入");
  if (snapshot_->revision != catalog.snapshot_revision_)
    return fail({}, "目录快照已过期");
  auto& [kind, authority, settings, previous, rules] = request;
  if ((kind != import_kind::initial && kind != import_kind::reimport) ||
      (kind == import_kind::reimport) != previous.has_value())
    return fail({}, "导入方式与历史证据不符");
  if (previous && previous->authority != authority)
    return fail({}, "切换配对来源需要显式迁移");
  if (authority != pairing_source::automatic && authority != pairing_source::settings)
    return fail({}, "未知配对来源");
  if ((authority == pairing_source::settings && settings.empty()) ||
      (authority == pairing_source::automatic && !settings.empty()))
    return fail({}, "配对来源与设置不符");

  // 自动重导入只验证已保存的入口，新增声明不参与竞争。
  program_selection first;
  std::span<const program_selection> selected = settings;
  if (authority == pairing_source::automatic) {
    if (previous)
      selected = previous->programs;
    else {
      first.key = "default";
      first.entries.assign(catalog.entries().begin(), catalog.entries().end());
      selected = {&first, 1};
    }
  }
  auto resolved = normalize(selected, catalog, authority);
  if (resolved.failed())
    return caors::unexpected{resolved.error()};
  if (previous && authority == pairing_source::settings) {
    auto saved = normalize(previous->programs, catalog, authority);
    if (saved.failed())
      return caors::unexpected{saved.error()};
    auto changes = std::ranges::mismatch(saved.value(), resolved.value());
    if (changes.in1 != saved.value().end())
      return fail(changes.in1->key, "Program 表变化需要显式迁移");
    if (changes.in2 != resolved.value().end())
      return fail(changes.in2->key, "新增 Program 需要显式迁移");
  }
  program_definition simple{{"default", {}}, {}, feature_scope::exact};
  if (authority == pairing_source::automatic && rules.programs.empty() && rules.features.empty() &&
      rules.states.empty() && rules.properties.empty() && rules.passes.empty() &&
      resolved.value().front().entries.front().condition.empty())
    rules.programs = {&simple, 1};
  if (auto r = validate_definition(rules); r.failed())
    return caors::unexpected{build_error{step::resolve, r.error(), {}}};
  if (rules.programs.size() != resolved.value().size())
    return fail({}, "规则与配对数量不符");
  for (auto& p : resolved.value())
    if (std::ranges::none_of(rules.programs, [&](auto& r) { return r.id.name == p.key; }))
      return fail(p.key, "缺少匹配的 Program 规则");
  auto data = std::make_shared<shader_definition::storage>();
  data->authority = authority;
  data->conditions = catalog.conditions_;
  data->snapshot_revision = catalog.snapshot_revision_;
  data->programs = std::move(resolved.value());
  data->copy_rules(rules);
  if (!data->fingerprint(catalog.revision()))
    return fail({}, "无法计算定义摘要");
  return shader_definition(std::move(data));
}

build_result<shader_definition>
build_session::migrate_pairing(const source_catalog& catalog, const shader_definition& previous,
                               std::span<const program_selection> settings,
                               const program_request& request, const program_artifact& baseline) {
  if (!previous.data_ || previous.programs().size() != 1 || request.program != "default" ||
      previous.programs().front().key != request.program)
    return fail({}, "仅唯一 default Program 可切换配对来源");
  const auto next = settings.empty() ? pairing_source::automatic : pairing_source::settings;
  if (previous.authority() == next)
    return fail("default", "配对来源没有改变");
  // 反向迁移必须重新证明自动配对唯一，不可沿用重导入时锁定旧入口的捷径。
  auto candidate = resolve(catalog, {import_kind::initial, next, settings, {}, previous.rules()});
  if (candidate.failed())
    return caors::unexpected{candidate.error()};
  if (!std::ranges::equal(candidate.value().programs(), previous.programs()))
    return fail("default", "迁移不能改变入口组合或 Program 键");
  auto planned = plan(candidate.value(), request);
  if (planned.failed())
    return caors::unexpected{planned.error()};
  if (planned.value().key() != baseline.key)
    return fail("default", "变体身份不匹配");
  auto built = compile(planned.value());
  if (built.failed())
    return caors::unexpected{built.error()};
  auto& output = built.value();
  if (!std::ranges::equal(output.dependencies, baseline.dependencies,
                          [](auto& a, auto& b) { return a.path == b.path && a.text == b.text; }))
    return fail("default", "迁移期间源码依赖已变化，请先完成重导入");
  for (auto& target : output.targets) {
    auto old = std::ranges::find(baseline.targets, target.profile, &target_artifact::profile);
    if (old == baseline.targets.end() ||
        !std::ranges::equal(target.entries, old->entries, [](auto& a, auto& b) {
          return a.source == b.source && a.emitted_name == b.emitted_name &&
                 std::ranges::equal(a.arguments(), b.arguments()) && a.constants == b.constants &&
                 a.layout == b.layout && a.paired_layout == b.paired_layout && a.code() == b.code();
        }))
      return fail("default", "迁移目标、阶段接口或实现不一致");
  }
  if (output.targets.size() != baseline.targets.size())
    return fail("default", "迁移缺少原目标");
  return candidate;
}

bool build_session::owns(const program_plan& plan) const noexcept {
  return snapshot_ && thread_ == std::this_thread::get_id() && plan.creator_.lock() == snapshot_;
}

build_result<program_plan> build_session::plan(const shader_definition& shader,
                                               program_request request) {
  auto reject = [&](caors::string reason, caors::string condition = {}) {
    return caors::unexpected{build_error{
        step::plan, {caors::string(request.program), std::move(reason)}, std::move(condition)}};
  };
  if (!snapshot_ || thread_ != std::this_thread::get_id() || active_)
    return reject("会话失效、跨线程或重入");
  if (!shader.data_ || shader.data_->snapshot_revision != snapshot_->revision)
    return reject("定义失效或快照修订不符");
  if (request.targets.empty() || request.targets.size() > detail::targets.size())
    return reject("目标数量无效");
  program_plan result;
  for (auto& profile : request.targets) {
    if (!detail::find_target(profile.format) || profile.profile != "portable")
      return reject("未知目标或能力配置");
    if (std::ranges::find(result.targets_, profile.format, &target_profile::format) !=
        result.targets_.end())
      return reject("重复目标");
    result.targets_.push_back(profile);
  }
  std::ranges::sort(result.targets_, {}, &target_profile::format);
  auto projection =
      project_variant(shader.rules(), {request.program, request.program}, request.inputs);
  if (projection.failed())
    return caors::unexpected{build_error{step::plan, projection.error(), {}}};
  result.variant_ = std::move(projection.value());
  auto selected = std::ranges::find(shader.programs(), request.program, &program_selection::key);
  if (selected == shader.programs().end())
    return reject("缺少已验证的入口组合");
  result.entries_ = selected->entries;
  result.arguments_.resize(result.entries_.size());
  for (auto& [execution, args] : request.specializations) {
    auto entry = std::ranges::find(result.entries_, execution, &entry_ref::execution);
    if (entry == result.entries_.end() || args.empty())
      return reject("特化阶段不存在或实参为空");
    auto& out = result.arguments_[static_cast<std::size_t>(entry - result.entries_.begin())];
    if (!out.empty())
      return reject("同一阶段重复特化");
    for (auto& arg : args)
      if (auto* type = std::get_if<generic_type>(&arg);
          type && (*type < generic_type::float32 || *type > generic_type::uint32))
        return reject("不支持的泛型类型实参");
    out.assign(args.begin(), args.end());
  }
  auto& key = result.entries_.front().condition;
  auto& conditions = shader.data_->conditions;
  auto found = std::ranges::find(conditions, key, &source_catalog::condition_input::key);
  if (found == conditions.end())
    return reject("缺少分析条件", key);

  // 分析条件固定入口可见性，Feature 不能静默覆盖同名条件宏。
  auto macros = found->macros;
  for (auto& macro : result.variant_.macros) {
    auto old = std::ranges::find(macros, macro.name, &shader_macro::name);
    if (old == macros.end())
      macros.push_back(macro);
    else if (old->value != macro.value)
      return reject("离线编码与分析条件冲突 " + macro.name, key);
  }
  caors::sha256_digest effective = shader.revision();
  if (macros.size() != found->macros.size()) {
    caors::vector<std::string_view> roots;
    caors::vector<entry_request> explicit_entries;
    for (auto& entry : result.entries_) {
      if (std::ranges::find(roots, entry.module) == roots.end())
        roots.push_back(entry.module);
      if (std::ranges::any_of(found->requests, [&](const auto& r) {
            return r.module == entry.module && r.function == entry.function &&
                   r.execution == entry.execution;
          }))
        explicit_entries.push_back({entry.module, entry.function, entry.execution});
    }
    // 默认条件没有键。临时命名只用于显式传递投影后的宏，不修改保存的入口身份。
    std::string_view name = key.empty() ? std::string_view("projected") : std::string_view(key);
    const analysis_case cases[] = {{name, macros, explicit_entries}};
    auto actual = analyze(roots, cases);
    if (actual.failed()) {
      auto error = std::move(actual.error());
      error.condition = key;
      return caors::unexpected{std::move(error)};
    }
    for (auto entry : result.entries_) {
      entry.condition = name;
      if (std::ranges::count(actual.value().entries(), entry) != 1)
        return reject("投影后入口缺失或签名变化 " + entry.module + " / " + entry.function, key);
    }
    effective = actual.value().revision();
  }
  result.variant_.macros = std::move(macros);
  detail::input_hash hash;
  auto failed = [&] { return reject("无法计算计划指纹", key); };
  const char* version = spGetBuildTagString();
  if (!version || !*version || !hash.text("granit.request.v7/spirv_1_3/wgsl/entry/WX") ||
      !hash.text(version) || !hash.number(tools_.revision.has_value()) ||
      (tools_.revision && !hash.hash.update(*tools_.revision).ok()) ||
      !hash.text(request.program) || !hash.number(result.key().features.size()))
    return failed();
  if (!hash.number(result.entries_.size()))
    return failed();
  for (auto& e : result.entries_)
    if (!hash.text(e.module) || !hash.text(e.function) || !hash.text(e.signature) ||
        !hash.text(e.condition) || !hash.stage(e.execution))
      return failed();
  for (auto& f : result.key().features)
    if (!hash.hash.update(std::as_bytes(std::span(f.guid.bytes()))).ok() || !hash.number(f.value))
      return failed();
  if (!hash.number(result.variant_.macros.size()))
    return failed();
  for (auto& m : result.variant_.macros)
    if (!hash.text(m.name) || !hash.number(m.value))
      return failed();
  for (auto& args : result.arguments_) {
    if (!hash.number(args.size()))
      return failed();
    for (auto& arg : args)
      if (!hash.number(arg.index()) ||
          !std::visit([&](auto v) { return hash.number(static_cast<std::uint32_t>(v)); }, arg))
        return failed();
  }
  if (!hash.number(result.targets_.size()))
    return failed();
  for (auto& t : result.targets_)
    if (!hash.number(static_cast<unsigned>(t.format)) || !hash.text(t.profile))
      return failed();
  result.request_ = hash.hash.digest();
  detail::input_hash snapshot;
  if (!snapshot.hash.update(result.request_).ok() ||
      !snapshot.hash.update(shader.revision()).ok() || !snapshot.hash.update(effective).ok())
    return failed();
  result.fingerprint_ = snapshot.hash.digest();
  result.creator_ = snapshot_;
  return result;
}
} // namespace granit::shader_tools
