// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "input_hash.h"
#include <algorithm>
#include <deque>
#include <granit/shader_tools/compiler.h>

namespace granit::shader_tools {
namespace {
auto fail(std::string location, std::string message, std::string condition = {}) {
  return caors::unexpected{
      build_error{step::resolve, {std::move(location), std::move(message)}, std::move(condition)}};
}
using selections = std::vector<program_selection>;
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
  caors::sha256_digest revision;
  std::deque<std::string> strings;
  std::deque<std::vector<symbol>> lists;
  std::deque<std::vector<feature_encoding>> domains;
  std::vector<feature_definition> features;
  std::vector<pass_definition> passes;
  std::vector<program_definition> scopes;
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
            !h.text(e.condition) || !h.number(static_cast<unsigned>(e.execution)))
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
  data->programs = std::move(resolved.value());
  data->copy_rules(rules);
  if (!data->fingerprint(catalog.revision()))
    return fail({}, "无法计算定义摘要");
  return shader_definition(std::move(data));
}
} // namespace granit::shader_tools
