// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "program.h"
#include <algorithm>
#include <granit/standard/material/surface.h>

namespace granit::rendering::detail {
inline bool sampled_mask(const material& m) {
  return m.alpha() == alpha_mode::mask && m.definition().group_index() == 1 &&
         standard_surface::matches(m.definition());
}

// 辅助通道没有视图组。直接把材质组绑定到第零组，允许它携带未读取的其他贴图。
inline const gpu::reflected_entry* mask_entry(gpu::shader_program::stages stages) {
  if (!stages.vertex || !stages.fragment)
    return nullptr;
  constexpr auto fragment = gpu::shader_stage::fragment;
  auto* entry = stages.fragment->reflection.find("main", fragment);
  if (!entry || entry->bindings.size() != 3 || !standard_surface_layout::matches_block(*entry))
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
