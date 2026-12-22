// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "macro.h"
#include <algorithm>
#include <caors/containers/map.h>
#include <caors/containers/string.h>
#include <caors/containers/unordered_set.h>
#include <granit/shader_tools/compiler.h>

namespace granit::shader_tools {
namespace {
using names = caors::unordered_set<std::string_view>;
using status = caors::result<void, diagnostic>;
status fail(symbol item, caors::string message) {
  return caors::unexpected{
      diagnostic{caors::string(item.location), message + " " + caors::string(item.name)}};
}
status add(symbol s, names& seen) {
  if (s.name.empty() || s.name.find(char{}) != s.name.npos)
    return fail(s, "无效名称");
  if (!seen.insert(s.name).second)
    return fail(s, "重复名称");
  return {};
}
status references(std::span<const symbol> refs, const names& known, const char* error) {
  names used;
  for (auto s : refs) {
    if (!known.contains(s.name))
      return fail(s, error);
    if (auto result = add(s, used); result.failed())
      return result;
  }
  return {};
}
using feature_table = caors::map<caors::guid, const feature_definition*>;
auto encoding(const feature_definition& feature, std::uint32_t value) {
  return std::ranges::find(feature.domain, value, &feature_encoding::value);
}
const feature_definition& lookup(definition input, symbol ref) {
  return *std::ranges::find_if(input.features, [&](auto& f) { return f.id.name == ref.name; });
}
status validate(definition input, feature_table& table) {
  names properties, features, states, passes, programs;
  for (auto [items, symbols] :
       {std::pair{input.properties, &properties}, std::pair{input.states, &states}})
    for (auto s : items)
      if (auto r = add(s, *symbols); r.failed())
        return r;
  for (auto& feature : input.features) {
    if (auto r = add(feature.id, features); r.failed())
      return r;
    if (!feature.guid || feature.source < feature_source::material ||
        feature.source > feature_source::profile || !detail::valid_macro(feature.macro) ||
        feature.domain.empty())
      return fail(feature.id, "无效的离线维度");
    auto [first, inserted] = table.emplace(feature.guid, &feature);
    if (!inserted)
      return fail(feature.id, "重复 GUID，首次声明于 " + caors::string(first->second->id.location));
    caors::unordered_set<std::uint32_t> values;
    for (auto item : feature.domain)
      if (!values.insert(item.value).second)
        return fail(feature.id, "逻辑值存在重复编码");
    if (feature.default_value && !values.contains(*feature.default_value))
      return fail(feature.id, "默认值不在允许域内");
  }
  for (auto& program : input.programs) {
    if (auto r = add(program.id, programs); r.failed())
      return r;
    if (program.scope != feature_scope::exact && program.scope != feature_scope::conservative)
      return fail(program.id, "程序消费范围未确认");
    if (auto r = references(program.offline_features, features, "未知离线维度"); r.failed())
      return r;
    names macros;
    for (auto ref : program.offline_features)
      if (!macros.insert(lookup(input, ref).macro).second)
        return fail(ref, "程序内重复写入同一宏");
  }
  for (auto& pass : input.passes) {
    if (auto r = add(pass.id, passes); r.failed())
      return r;
    if (!states.contains(pass.state.name))
      return fail(pass.state, "未知状态");
    if (auto r = references(pass.properties, properties, "未知属性"); r.failed())
      return r;
    if (!programs.contains(pass.program.name))
      return fail(pass.program, "未知程序");
  }
  return {};
}
}
caors::result<void, diagnostic> validate_definition(definition input) {
  feature_table table;
  return validate(input, table);
}
caors::result<projected_variant, diagnostic>
project_variant(definition input, symbol program, std::span<const feature_input> values) {
  feature_table table;
  if (auto valid = validate(input, table); valid.failed())
    return caors::unexpected{valid.error()};
  auto selected =
      std::ranges::find_if(input.programs, [&](auto& p) { return p.id.name == program.name; });
  if (selected == input.programs.end())
    return caors::unexpected{
        diagnostic{caors::string(program.location), "未知程序 " + caors::string(program.name)}};
  // 非当前程序使用的显式输入也必须合法，避免错误供值被投影静默丢弃。
  caors::map<caors::guid, const feature_input*> supplied;
  for (auto& value : values) {
    auto pos = table.find(value.guid);
    if (pos == table.end())
      return caors::unexpected{diagnostic{caors::string(value.location), "未知离线维度 GUID"}};
    auto& feature = *pos->second;
    if (feature.source != value.source || encoding(feature, value.value) == feature.domain.end())
      return caors::unexpected{diagnostic{caors::string(value.location),
                                          "供值来源或取值不符 " + caors::string(feature.id.name) +
                                              "，声明于 " + caors::string(feature.id.location)}};
    auto [first, inserted] = supplied.emplace(value.guid, &value);
    if (!inserted)
      return caors::unexpected{
          diagnostic{caors::string(value.location), "重复供值 " + caors::string(feature.id.name) +
                                                        "，首次供值于 " +
                                                        caors::string(first->second->location)}};
  }
  projected_variant result;
  result.key.program = program.name;
  for (auto ref : selected->offline_features) {
    auto& feature = lookup(input, ref);
    auto value = feature.default_value;
    if (auto pos = supplied.find(feature.guid); pos != supplied.end())
      value = pos->second->value;
    if (!value)
      return caors::unexpected{
          diagnostic{caors::string(ref.location),
                     result.key.program + " 缺少必填维度 " + caors::string(ref.name)}};
    result.key.features.push_back({feature.guid, *value});
  }
  std::ranges::sort(result.key.features, {}, &feature_value::guid);
  for (auto [guid, value] : result.key.features) {
    auto& feature = *table.at(guid);
    result.macros.push_back({caors::string(feature.macro), encoding(feature, value)->macro_value});
  }
  return result;
}
} // namespace granit::shader_tools
