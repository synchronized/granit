// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../gpu/shader/interface.h"
#include <algorithm>
#include <bit>
#include <granit/gpu/shader/reflection.h>
namespace granit::gpu::detail {
inline bool valid_name(std::string_view name) {
  return !name.empty() && name.find(char{}) == name.npos;
}
inline bool valid_entry(const reflected_entry& entry) {
  if (!valid_name(entry.name) ||
      std::ranges::find(detail::stages, entry.stage) == detail::stages.end())
    return false;
  if (entry.constants.size() > 65536 ||
      (entry.stage == shader_stage::compute && !entry.constants.empty()))
    return false;
  for (std::size_t i = 0; i < entry.constants.size(); ++i) {
    auto& c = entry.constants[i];
    if (!valid_name(c.name) || c.id > 65535)
      return false;
    for (auto& prior : entry.constants.first(i))
      if (prior.name == c.name || prior.id == c.id)
        return false;
  }
  for (std::size_t i = 0; i < entry.bindings.size(); ++i) {
    auto& b = entry.bindings[i];
    if (b.visibility != entry.stage || !detail::valid_binding(b.kind) ||
        !detail::valid_sampling(b.kind, b.sampling) ||
        (!detail::buffer_binding(b.kind) && b.min_size))
      return false;
    for (auto& prior : entry.bindings.first(i))
      if (prior.group == b.group && prior.binding == b.binding)
        return false;
  }
  for (std::size_t i = 0; i < entry.members.size(); ++i) {
    auto& m = entry.members[i];
    auto binding = std::ranges::find_if(
        entry.bindings, [&](auto& b) { return b.group == m.group && b.binding == m.binding; });
    if (binding == entry.bindings.end() || !detail::buffer_binding(binding->kind) ||
        !m.valid_type() || !valid_name(m.name) || !m.size || !std::has_single_bit(m.alignment) ||
        m.offset % m.alignment || m.offset > binding->min_size ||
        m.size > binding->min_size - m.offset)
      return false;
    if (m.matrix != matrix_layout{} &&
        (!m.matrix.valid() || binding->kind != binding_kind::uniform_buffer || !m.count ||
         m.alignment != 16 || m.size != m.matrix.dimension * m.matrix.stride))
      return false;
    // 用剩余容量除以步长，避免数组末端计算溢出。
    if (!m.count) {
      if (entry.stage != shader_stage::compute || binding->kind != binding_kind::storage_buffer ||
          m.offset || m.stride != m.size || m.alignment != m.size ||
          (m.size != 4 && m.size != 8 && m.size != 16))
        return false;
    } else if ((m.count > 1 || m.stride) &&
               (m.stride < m.size || m.stride % m.alignment ||
                m.count - 1 > (binding->min_size - m.offset - m.size) / m.stride))
      return false;
    for (auto& prior : entry.members.first(i)) {
      if (prior.group != m.group || prior.binding != m.binding)
        continue;
      auto end = [](auto& field) {
        return field.offset + (field.count - 1) * field.stride + field.size;
      };
      if (!prior.count || !m.count || prior.name == m.name ||
          (m.offset < end(prior) && prior.offset < end(m)))
        return false;
    }
  }
  return true;
}
}
