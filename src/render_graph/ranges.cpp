// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Granit contributors

#include "definition.h"
#include <algorithm>

namespace granit::render_graph::detail {
region normalize(const resource& r, access_range range) {
  bool whole = std::holds_alternative<std::monostate>(range);
  if (auto* b = std::get_if<gpu::buffer_desc>(&r.desc)) {
    if (whole)
      return {{0, b->size}};
    auto* sub = std::get_if<buffer_range>(&range);
    if (!sub || !sub->size || sub->offset >= b->size || sub->size > b->size - sub->offset)
      return {};
    return {{sub->offset, sub->offset + sub->size}};
  }
  auto& t = std::get<gpu::texture_desc>(r.desc);
  if (whole)
    return {{0, std::uint64_t(t.layers) * t.mip_levels}};
  auto* sub = std::get_if<gpu::texture_view_desc>(&range);
  if (!sub || sub->base_layer >= t.layers || sub->base_mip >= t.mip_levels)
    return {};
  auto layers = sub->layer_count ? sub->layer_count : t.layers - sub->base_layer;
  auto mips = sub->mip_count ? sub->mip_count : t.mip_levels - sub->base_mip;
  if (layers > t.layers - sub->base_layer || mips > t.mip_levels - sub->base_mip)
    return {};
  // 每级对应连续的层区间，最多展开 32 级，不按层数分配。
  region out;
  for (unsigned i = 0; i < mips; ++i) {
    auto start = std::uint64_t(sub->base_mip + i) * t.layers + sub->base_layer;
    out.push_back({start, start + layers});
  }
  return out;
}
bool intersects(const region& a, const region& b) {
  for (auto x : a)
    for (auto y : b)
      if (x.begin < y.end && y.begin < x.end)
        return true;
  return false;
}
void subtract(region& remaining, const region& covered) {
  region next(remaining.get_allocator());
  subtract(remaining, covered, next);
}
void subtract(region& remaining, const region& covered, region& next) {
  next.clear();
  for (auto x : remaining) {
    for (auto y : covered) {
      if (y.end <= x.begin)
        continue;
      if (y.begin >= x.end)
        break;
      if (x.begin < y.begin)
        next.push_back({x.begin, y.begin});
      x.begin = std::max(x.begin, y.end);
      if (x.begin >= x.end)
        break;
    }
    if (x.begin < x.end)
      next.push_back(x);
  }
  remaining.swap(next);
}
} // namespace granit::render_graph::detail
