// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../rendering/draw_access.h"
#include "program.h"
#include <algorithm>
#include <cstring>
#include <granit/standard/material/surface.h>

namespace granit::rendering::detail {
inline bool sampled_mask(const material& m) {
  return m.alpha() == alpha_mode::mask && m.definition().group_index() == 1 &&
         standard_surface::matches(m.definition());
}

// 只读已发布快照。阴影与拾取仅访问基色，不能依赖其他槽的坐标。
inline std::optional<bool> requires_uv1(const material& m, bool base_only) {
  auto bytes = draw_access::constants(m);
  if (bytes.size() != standard_surface_layout::mapped_byte_size)
    return {};
  bool required = false;
  for (unsigned slot = 0; slot < (base_only ? 1u : 5u); ++slot) {
    float rows[8];
    std::memcpy(rows, bytes.data() + standard_surface_layout::byte_size + slot * sizeof(rows),
                sizeof(rows));
    for (float v : rows)
      if (!std::isfinite(v))
        return {};
    if ((rows[3] != 0 && rows[3] != 1) || rows[7] != 0 ||
        (slot == 2 && (rows[3] || rows[1] || rows[4] || rows[0] <= 0 || rows[5] <= 0)))
      return {};
    required |= rows[3] == 1;
  }
  return required;
}

// 辅助通道没有视图组。直接把材质组绑定到第零组，允许它携带未读取的其他贴图。
inline const gpu::reflected_entry* mask_entry(gpu::shader_program::stages stages) {
  if (!stages.vertex || !stages.fragment)
    return nullptr;
  constexpr auto fragment = gpu::shader_stage::fragment;
  auto* entry = stages.fragment->reflection.find("main", fragment);
  if (!entry || entry->bindings.size() != 3 ||
      !standard_surface_layout::matches_block(*entry, 0, true))
    return nullptr;
  for (auto& resource : standard_surface_layout::textured_description().resources) {
    auto it = std::ranges::find_if(entry->bindings, [&](auto& b) {
      return b.group == 0 && b.binding == resource.bindings.front();
    });
    if (it == entry->bindings.end() || it->kind != resource.kind || it->visibility != fragment ||
        it->sampling != resource.sampling)
      return nullptr;
  }
  return entry;
}
} // namespace granit::rendering::detail
