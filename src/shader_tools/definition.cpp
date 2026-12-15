// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include <granit/shader_tools/compiler.h>
#include <unordered_set>

namespace granit::shader_tools {
namespace {
using names = std::unordered_set<std::string_view>;
using status = caors::result<void, diagnostic>;
status fail(symbol item, std::string message) {
  return caors::unexpected{
      diagnostic{std::string(item.location), message + " " + std::string(item.name)}};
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
}
caors::result<void, diagnostic> validate_definition(definition input) {
  names properties, variants, states, passes;
  for (auto [items, table] :
       {std::pair{input.properties, &properties}, std::pair{input.variants, &variants},
        std::pair{input.states, &states}})
    for (auto s : items)
      if (auto r = add(s, *table); r.failed())
        return r;
  for (auto& pass : input.passes) {
    if (auto r = add(pass.id, passes); r.failed())
      return r;
    if (!states.contains(pass.state.name))
      return fail(pass.state, "未知状态");
    if (auto r = references(pass.properties, properties, "未知属性"); r.failed())
      return r;
    if (auto r = references(pass.variants, variants, "未知变体"); r.failed())
      return r;
  }
  return {};
}
} // namespace granit::shader_tools
