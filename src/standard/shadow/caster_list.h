// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#pragma once
#include "../../rendering/draw_list_access.h"
#include "../forward/storage.h"
#include <algorithm>

namespace granit::rendering::detail {
// 只在同一次 Forward 准备中比较。快照存储仍被两个视图持有，不能用局部版本号代替。
inline bool same_selection(const visibility& main, const visibility& casters) noexcept {
  return main.source() && casters.source() &&
         main.source()->objects().data() == casters.source()->objects().data() &&
         std::ranges::equal(main.visible(), casters.visible(), [](auto& a, auto& b) {
           return a.index == b.index && a.resident == b.resident;
         });
}

inline bool blended(const draw_packet& packet) {
  return packet.binding.alpha() == alpha_mode::blend;
}

// 主视图仅借用到 begin 返回。跨异步阶段只保留不可变绘制包。
struct shadow_draw_source {
  const visibility& view;
  std::shared_ptr<const draw_list> draws;
  std::span<const draw_batch> batches;
  std::span<forward_pool> storage{};

  bool reusable(const visibility& casters) const noexcept {
    // 含混合透明包时不提供预分批结果。
    return (!batches.empty() || draws->packets().empty()) && same_selection(view, casters);
  }
};
} // namespace granit::rendering::detail
